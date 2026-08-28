#include <WiFi.h>        // Suporte a conexao wifi
#include <WiFiManager.h> // Suporte a provisionamento de Wi-Fi via portal cativo (lib "WiFiManager" de tzapu)
#include <HTTPClient.h>  // Suporte a requisicao http
#include <MFRC522.h>     // Suporte ao RFID, detector de cartao
#include <SPI.h>         // Suporte ao barramento
#include <NTPClient.h>   // Suporte a controle de tempo
#include <WiFiUdp.h>     // Suporte a requisicao UDP
#include <time.h>        // Suporte a manipulacao de tempo
#include <Arduino.h>     // Suporte a IDE, extensao vscode
#include <cstring>       // Suporte a string
#include <vector>        // Suporte a vetor
#include <PZEM004Tv30.h> // Suporte ao sensor PZEM-004T v3.0
#include <string>        // Suport a manipulacao de string

// Sensor PZEM-004T v3.0
#define PZEM_RX_PIN 16
#define PZEM_TX_PIN 17
#define PZEM_SERIAL Serial2
#define CONSOLE_SERIAL Serial
PZEM004Tv30 pzem(PZEM_SERIAL, PZEM_RX_PIN, PZEM_TX_PIN);

// Pinos RFID
#define SS_PIN 21     // SDA
#define RST_PIN 22    // RST

#define led_azul 32
#define led_vermelho 33
#define led_verde 25

// LED RGB de anodo comum: o pino comum vai para o positivo, e cada
// perna de cor precisa ir para LOW (GND) para acender. Ou seja, a
// lógica é invertida em relação a um LED comum/catodo comum.
const int LED_ON = LOW;
const int LED_OFF = HIGH;

const int input_rele = 15;
const int input_rele2 = 0;

// Botão físico para "esquecer" a rede Wi-Fi salva e abrir o portal de
// configuração do WiFiManager de novo. Ligar um botão entre esse pino e
// o GND (usa o pull-up interno do ESP32, então pressionado = LOW).
const int BOTAO_RESET_WIFI = 4;
const unsigned long BOTAO_RESET_TEMPO = 3000; // ms segurando para resetar

bool releOpen = false;

// SSID/senha não ficam mais fixos no código: o WiFiManager guarda as
// credenciais na flash do ESP32 depois que o usuário configura pelo
// portal cativo (veja conecta_wifi() e configModeCallback()).
WiFiManager wm;

std::vector<String> listaAcesso;

const char* ntpServer = "pool.ntp.org";
WiFiUDP ntpUDP;
NTPClient timeClient(ntpUDP, ntpServer, (-3600*3));

const char* url_cadastrar_tag = "http://10.82.177.9:5050/cadastro_tag";
const char* url_verificar_tag = "http://10.82.177.9:5050/verificar_tag";
const char* url_registro_log  = "http://10.82.177.9:5050/registro_log";

String tag_mestre = "95A296BB";
bool god_mode = false;
unsigned long timeout = 5000;
unsigned long start_time = 0;
String uid_excluir = "";
bool excluir = false;

String data_inicial = "";
String hora_inicial = "";
String data_final = "";
String hora_final = "";

String uid_atual = "";
String uid_uso = "";

int ocioso;

bool b_inicial = false;
bool b_final = false;
bool desconectado = false;
bool resetOK = false;

float energiaGasta = 0.0;

time_t epochTime;

bool acesso = false;

struct tm *ptm;

int day;
int month;
int year;

char formattedDate[11];

MFRC522 mfrc522(SS_PIN, RST_PIN);

bool pzem004() {
  // Print the custom address of the PZEM
  CONSOLE_SERIAL.print("Custom Address:");

  int check = pzem.readAddress();

  CONSOLE_SERIAL.println(pzem.readAddress(), HEX);

  if (check == 1 && resetOK == false) {
    pzem.resetEnergy();
    resetOK = true;
  }

  // Read the data from the sensor
  float voltage = pzem.voltage();
  float current = pzem.current();
  float power = pzem.power();
  float energy = pzem.energy();
  float frequency = pzem.frequency();
  float pf = pzem.pf();

  energiaGasta = energy;

  // Check if the data is valid
  // Print the values to the Serial console
  CONSOLE_SERIAL.print("Voltage: ");      CONSOLE_SERIAL.print(voltage);      CONSOLE_SERIAL.println("V");
  CONSOLE_SERIAL.print("Current: ");      CONSOLE_SERIAL.print(current);      CONSOLE_SERIAL.println("A");
  CONSOLE_SERIAL.print("Power: ");        CONSOLE_SERIAL.print(power);        CONSOLE_SERIAL.println("W");
  CONSOLE_SERIAL.print("Energy: ");       CONSOLE_SERIAL.print(energy,3);     CONSOLE_SERIAL.println("kWh");
  CONSOLE_SERIAL.print("Frequency: ");    CONSOLE_SERIAL.print(frequency, 1); CONSOLE_SERIAL.println("Hz");
  CONSOLE_SERIAL.print("PF: ");           CONSOLE_SERIAL.println(pf);

  CONSOLE_SERIAL.println();

  if (current < 0.05) {
    return false;
  } else {
    return true;
  }
}


// Chamado pelo WiFiManager quando não há rede salva (ou ela falhou) e o
// ESP32 abriu o próprio ponto de acesso para configuração.
void configModeCallback(WiFiManager *myWiFiManager) {
  Serial.println("Sem rede configurada ou falha ao conectar.");
  Serial.println("Conecte-se ao Wi-Fi \"" + String(myWiFiManager->getConfigPortalSSID()) +
                  "\" e abra 192.168.4.1 para configurar a rede de casa.");
  // Azul aceso fixo enquanto o portal de configuração estiver aberto
  digitalWrite(led_azul, LED_ON);
}

void conecta_wifi() {
  wm.setAPCallback(configModeCallback);

  // Tenta conectar com a rede salva na flash. Se não houver rede salva,
  // ou a conexão falhar, o ESP32 abre um Wi-Fi próprio ("Tomada-TCC-Setup")
  // com portal cativo: o usuário conecta o celular nele, digita o SSID e
  // a senha da rede de casa, e o WiFiManager salva isso na flash para as
  // próximas vezes.
  bool conectado = wm.autoConnect("Tomada-TCC-Setup");

  if (!conectado) {
    Serial.println("Não foi possível conectar (tempo do portal esgotado). Reiniciando...");
    delay(1000);
    ESP.restart();
  }

  Serial.println("\nConectado! IP: " + WiFi.localIP().toString());
  // Conectado: azul apaga (ele só volta a acender no god mode)
  digitalWrite(led_azul, LED_OFF);
}

String ler_uid(MFRC522::Uid uid) {
  String uid_atual = "";
  for (byte i = 0; i < uid.size; i++) {
    uid_atual += String(uid.uidByte[i] < 0x10 ? "0" : "") + String(uid.uidByte[i], HEX);
  }
  uid_atual.toUpperCase();
  return uid_atual;
}

// Funcao de inicializacao
void setup() {
  Serial.begin(115200);   // Define taxa de tranferencia de dados
  SPI.begin();            // Inicia SPI barramento
  mfrc522.PCD_Init();     // Inicia MFRC522, controle RFID
  pinMode(led_vermelho, OUTPUT);
  pinMode(led_verde, OUTPUT);
  pinMode(led_azul, OUTPUT);
  pinMode(input_rele, OUTPUT);
  pinMode(input_rele2, OUTPUT);
  pinMode(BOTAO_RESET_WIFI, INPUT_PULLUP);

  // Garante que os 3 LEDs iniciam apagados (anodo comum = HIGH apagado)
  digitalWrite(led_vermelho, LED_OFF);
  digitalWrite(led_verde, LED_OFF);
  digitalWrite(led_azul, LED_OFF);

  conecta_wifi();
  timeClient.begin();
  CONSOLE_SERIAL.begin(115200);
  pzem.resetEnergy();
}

void loop() {
  // Botão de reset do Wi-Fi: se segurar pressionado por
  // BOTAO_RESET_TEMPO, apaga a rede salva e reinicia no modo de
  // configuração (portal cativo). Fica no topo do loop para ser checado
  // em toda iteração, mesmo quando não há cartão RFID presente.
  static unsigned long botao_pressionado_desde = 0;
  if (digitalRead(BOTAO_RESET_WIFI) == LOW) {
    if (botao_pressionado_desde == 0) {
      botao_pressionado_desde = millis();
    } else if (millis() - botao_pressionado_desde > BOTAO_RESET_TEMPO) {
      Serial.println("Botão segurado: apagando rede Wi-Fi salva e reiniciando...");
      digitalWrite(led_azul, LED_ON);
      wm.resetSettings();
      delay(500);
      ESP.restart();
    }
  } else {
    botao_pressionado_desde = 0;
  }

  if (!mfrc522.PICC_IsNewCardPresent() || !mfrc522.PICC_ReadCardSerial()) {
    if (acesso == true) {
    } else {
      return;
    }
  }

  uid_atual = ler_uid(mfrc522.uid);

  if (uid_atual == tag_mestre) {
    god_mode = !god_mode;
    if (god_mode) {
      Serial.println("GOD MODE ativado");
    } else {
      Serial.println("GOD MODE desativado");
    }
  } else if (god_mode) {
    if (WiFi.status() == WL_CONNECTED) {
      HTTPClient http;
      http.begin(url_cadastrar_tag);
      http.addHeader("Content-Type", "application/json");

      String payload = "{\"tag\":\"" + uid_atual + "\"}";
      int httpCode = http.POST(payload);

      String resposta = http.getString();
      Serial.println("Resposta do servidor: " + resposta);

      http.end();

      if (httpCode == 202 && !excluir) {
        Serial.println("Se deseja excluir a tag, aproxime o cartão novamente em 5s.");
        start_time = millis();
        uid_excluir = uid_atual;
        excluir = true;
      } else if (excluir) {
        unsigned long tempo_decorrido = millis() - start_time;
        if (tempo_decorrido > timeout && uid_excluir == uid_atual) {
          Serial.println("Tempo para confirmar exclusão expirou.");
          excluir = false;
          uid_excluir = "";
          start_time = 0;
        } else if (uid_atual == uid_excluir) {
          HTTPClient httpConfirmacao;
          String data_confirmar = "{\"tag\":\"" + uid_atual + "\",\"action\":\"exclusao\",\"excluir\":true}";
          httpConfirmacao.begin(url_cadastrar_tag);
          httpConfirmacao.addHeader("Content-Type", "application/json");
          int code = httpConfirmacao.POST(data_confirmar);
          Serial.println("Código de resposta: " + String(code));
          Serial.println("Resposta do servidor: " + httpConfirmacao.getString());
          httpConfirmacao.end();
          Serial.println("Tag " + uid_excluir + " excluída com sucesso!");
          excluir = false;
          uid_excluir = "";
          start_time = 0;
        } else {
          Serial.println("Aproxime a tag correta para efetuar a exclusão!");
        }
      }
      http.end();
    } else {
      Serial.println("Wi-Fi não conectado.");
    }
  } else if (uid_atual == uid_uso && acesso == false || uid_atual != uid_uso) {
    if (WiFi.status() == WL_CONNECTED) {
      HTTPClient http;
      http.begin(url_verificar_tag);
      http.addHeader("Content-Type", "application/json");
      String payload = "{\"tag\":\"" + uid_atual + "\"}";
      int httpCode = http.POST(payload);
      Serial.printf("Erro: %d\n", httpCode);
      if (httpCode < 0) {
        Serial.println("Erro ao verificar tag");
      }
      if (httpCode == 200) {
        acesso = true;
        ocioso = 5;
        b_inicial = false;
        b_final = false;
        desconectado = false;
        uid_uso = uid_atual;
        releOpen = true;
        resetOK = false;
        Serial.println("Tag Confirmada");
      } else {
        acesso = false;
        ocioso = 0;
      }
      http.end();
    }
  }

  if (acesso == true && b_inicial == false) { 
    timeClient.update();

    hora_inicial = timeClient.getFormattedTime();

    time_t epochTime = timeClient.getEpochTime();

    struct tm *ptm = localtime(&epochTime);

    int day = ptm->tm_mday;
    int month = ptm->tm_mon + 1;
    int year = ptm->tm_year + 1900;

    char formattedDate[11];
    sprintf(formattedDate, "%04d-%02d-%02d", year, month, day);

    data_inicial = String(formattedDate);
    b_inicial = true;
  }

  if (ocioso < 0 && acesso == true) {
    desconectado = true;
    acesso = false;
    Serial.println("Desconectado por ociosidade");
  }

    if (desconectado == true && b_final == false) {
    timeClient.update();

    hora_final = timeClient.getFormattedTime();

    epochTime = timeClient.getEpochTime();

    ptm = localtime(&epochTime);

    day = ptm->tm_mday;
    month = ptm->tm_mon + 1;
    year = ptm->tm_year + 1900;

    sprintf(formattedDate, "%04d-%02d-%02d", year, month, day);

    data_final = String(formattedDate);
    b_final = true;
  }

  if (desconectado == true) {
    if (WiFi.status() == WL_CONNECTED) {
        HTTPClient http;
        http.begin(url_registro_log);
        http.addHeader("Content-Type", "application/json");
        String payload = "{\"tag\": \"" + uid_atual + "\", \"data_inicial\": \"" + data_inicial + " " + hora_inicial +"\", \"data_final\": \"" + data_final + " " + hora_final + "\", \"kWh\": \"" + String(energiaGasta, 3) + "\"}";
        int httpCode = http.POST(payload);
        Serial.printf("Erro: %d\n", httpCode);
        if (httpCode < 0) {
          Serial.println("Erro ao verificar tag");
        }
        Serial.println("Resposta" + http.getString());
        http.end();
        desconectado = false;
  }
  }

  if (acesso == true && releOpen == true) {
    digitalWrite(input_rele, HIGH);
    digitalWrite(input_rele2, HIGH);
    pzem.resetEnergy();
    releOpen = false;
    Serial.println("Rele open");
  } else if (acesso == false && releOpen == false) {
    digitalWrite(input_rele, LOW);
    digitalWrite(input_rele2, LOW);
  }

  // Estado do LED, decidido do zero a cada iteração do loop (não fica
  // dependendo de flags de borda como releOpen), então sempre reflete
  // a situação atual:
  // - God mode ativo: azul aceso, vermelho e verde apagados (o azul
  //   tem prioridade sobre o indicador de tomada).
  // - God mode inativo: vermelho = tomada desligada, verde = tomada
  //   ligada, e azul apagado.
  if (god_mode) {
    digitalWrite(led_azul, LED_ON);
    digitalWrite(led_vermelho, LED_OFF);
    digitalWrite(led_verde, LED_OFF);
  } else {
    digitalWrite(led_azul, LED_OFF);
    if (acesso == true) {
      digitalWrite(led_verde, LED_ON);
      digitalWrite(led_vermelho, LED_OFF);
    } else {
      digitalWrite(led_verde, LED_OFF);
      digitalWrite(led_vermelho, LED_ON);
    }
  }

  if (pzem004()) {
    ocioso = 5;
  } else {
    ocioso -= 1;
  }

  delay(1000);
}
