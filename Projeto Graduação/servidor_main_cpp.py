# -*- coding: utf-8 -*-
"""
Servidor Flask mínimo, compatível com o firmware esp32/src/main.cpp.

Esse servidor implementa SOMENTE as 3 rotas que o main.cpp realmente chama:
  - POST /cadastro_tag   -> cadastra/exclui tag (usado no god_mode)
  - POST /verificar_tag  -> verifica se uma tag tem acesso liberado
  - POST /registro_log   -> recebe o log de uma sessão de uso (kWh consumido)

O banco (tags.db) é criado automaticamente na primeira execução,
com apenas as 2 tabelas que esse firmware precisa: tags e logs.

Como rodar:
    pip install flask
    python servidor_main_cpp.py

O servidor sobe em 0.0.0.0:5050 (mesma porta usada no main.cpp).
Descubra o IP da sua máquina na rede (ipconfig / ifconfig / ip a)
e atualize as 3 URLs no main.cpp se necessário:
    url_cadastrar_tag, url_verificar_tag, url_registro_log
"""

import sqlite3
from flask import Flask, request, jsonify

DB_PATH = "tags.db"

app = Flask(__name__)


def get_conn():
    conn = sqlite3.connect(DB_PATH)
    conn.row_factory = sqlite3.Row
    return conn


def init_db():
    conn = get_conn()
    cur = conn.cursor()
    cur.execute("""
        CREATE TABLE IF NOT EXISTS tags (
            tag TEXT PRIMARY KEY
        )
    """)
    cur.execute("""
        CREATE TABLE IF NOT EXISTS logs (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            tag TEXT NOT NULL,
            data_inicial TEXT,
            data_final TEXT,
            kWh REAL
        )
    """)
    conn.commit()
    conn.close()


@app.route("/cadastro_tag", methods=["POST"])
def cadastro_tag():
    """
    Espera: {"tag": "XXXX"}  -> cadastra
        ou: {"tag": "XXXX", "action": "exclusao", "excluir": true} -> exclui

    Códigos de retorno usados pelo main.cpp:
      201 -> tag cadastrada com sucesso
      202 -> tag já existe, pergunta se deseja excluir
      200 -> tag excluída com sucesso
    """
    dados = request.get_json(silent=True) or {}
    tag = dados.get("tag")
    excluir = dados.get("excluir", False)

    if not tag:
        return jsonify({"success": False, "message": "Tag não informada."}), 400

    conn = get_conn()
    cur = conn.cursor()
    cur.execute("SELECT * FROM tags WHERE tag = ?", (tag,))
    existente = cur.fetchone()

    if existente:
        if excluir:
            cur.execute("DELETE FROM tags WHERE tag = ?", (tag,))
            conn.commit()
            conn.close()
            return jsonify({"success": True, "message": f"Tag {tag} excluída com sucesso!"}), 200
        else:
            conn.close()
            return jsonify({"success": False, "message": f"Deseja excluir a tag {tag}?"}), 202
    else:
        cur.execute("INSERT INTO tags (tag) VALUES (?)", (tag,))
        conn.commit()
        conn.close()
        return jsonify({"success": True, "message": "Tag cadastrada com sucesso!"}), 201


@app.route("/verificar_tag", methods=["POST"])
def verificar_tag():
    """
    Espera: {"tag": "XXXX"}
    Retorna 200 se a tag tiver acesso liberado (existe na tabela tags),
    401 caso contrário. main.cpp só trata explicitamente o 200.
    """
    dados = request.get_json(silent=True) or {}
    tag = dados.get("tag")

    conn = get_conn()
    cur = conn.cursor()
    cur.execute("SELECT * FROM tags WHERE tag = ?", (tag,))
    encontrada = cur.fetchone()
    conn.close()

    if encontrada:
        return jsonify({"success": True, "message": "Tag encontrada!"}), 200
    else:
        return jsonify({"success": False, "message": "Tag não encontrada!"}), 401


@app.route("/registro_log", methods=["POST"])
def registro_log():
    """
    Espera: {"tag": "...", "data_inicial": "...", "data_final": "...", "kWh": "..."}
    Salva o log da sessão de uso no banco.
    """
    dados = request.get_json(silent=True) or {}
    tag = dados.get("tag")
    data_inicial = dados.get("data_inicial")
    data_final = dados.get("data_final")
    kwh = dados.get("kWh")

    try:
        kwh_float = float(kwh) if kwh is not None else 0.0
    except ValueError:
        kwh_float = 0.0

    conn = get_conn()
    cur = conn.cursor()
    cur.execute(
        "INSERT INTO logs (tag, data_inicial, data_final, kWh) VALUES (?, ?, ?, ?)",
        (tag, data_inicial, data_final, kwh_float),
    )
    conn.commit()
    conn.close()

    print(f"[LOG] tag={tag} inicio={data_inicial} fim={data_final} kWh={kwh_float}")
    return jsonify({"success": True, "message": "Recebido com sucesso!"}), 200


# --- Rotas auxiliares, só para consulta manual (não usadas pelo ESP32) ---

@app.route("/tags", methods=["GET"])
def listar_tags():
    conn = get_conn()
    cur = conn.cursor()
    cur.execute("SELECT tag FROM tags")
    tags = [row["tag"] for row in cur.fetchall()]
    conn.close()
    return jsonify({"tags": tags})


@app.route("/logs", methods=["GET"])
def listar_logs():
    conn = get_conn()
    cur = conn.cursor()
    cur.execute("SELECT * FROM logs ORDER BY id DESC")
    logs = [dict(row) for row in cur.fetchall()]
    conn.close()
    return jsonify({"logs": logs})


if __name__ == "__main__":
    init_db()
    app.run(host="0.0.0.0", port=5050)
