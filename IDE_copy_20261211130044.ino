
#include <SoftwareSerial.h>
#include <math.h>
#include <avr/wdt.h>

// ========================================
// 1. CONFIGURATION MATERIELLE
// ========================================

#define PIN_TEMP A0
#define PIN_HUM  A1
#define PIN_EXCITATION 7

SoftwareSerial esp(2, 3); // RX, TX

// ========================================
// 2. PARAMETRES DES CAPTEURS
// ========================================

const float R_FIXE = 10000.0;
const float R0 = 10000.0;
const float T0 = 298.15;
const float BETA = 3950.0;

const int HUM_SEC = 800;
const int HUM_HUMIDE = 350;

// ========================================
// 3. CONFIGURATION WIFI
// ========================================

const char WIFI_SSID[] = "NOM_WIFI";
const char WIFI_PASSWORD[] = "MOT_DE_PASSE";

// ========================================
// 4. CONFIGURATION CLOUD
// ========================================

// Remplacer par l'adresse réelle du serveur.
const char CLOUD_HOST[] = "192.168.1.100";
const int CLOUD_PORT = 80;
const char CLOUD_PATH[] = "/api/measurements";
const char API_KEY[] = "VOTRE_CLE_API";

// Identifiant du dispositif
const char DEVICE_ID[] = "SERRE_TVT_001";

// ========================================
// 5. VARIABLES
// ========================================

float temperature = 0;
float humidite = 0;

int rawTemp = 0;
int rawHum = 0;

unsigned long dernierCycle = 0;
const unsigned long INTERVALLE = 10000;

unsigned long compteurEnvois = 0;
unsigned long compteurReussis = 0;

// ========================================
// 6. LECTURE DES REPONSES ESP8266
// ========================================

String lireReponse(unsigned long duree) {

  String reponse = "";
  unsigned long debut = millis();

  while (millis() - debut < duree) {

    wdt_reset();

    while (esp.available()) {

      char c = esp.read();

      if (reponse.length() < 700) {
        reponse += c;
      }
    }
  }

  return reponse;
}

// ========================================
// 7. ENVOI DE COMMANDES AT
// ========================================

bool commandeAT(String commande,
                String attendu,
                unsigned long timeout) {

  while (esp.available()) esp.read();

  esp.println(commande);

  Serial.print("[ESP] ");
  Serial.println(commande);

  String retour = lireReponse(timeout);

  Serial.println(retour);

  return retour.indexOf(attendu) >= 0;
}

// ========================================
// 8. INITIALISATION WIFI
// ========================================

bool connecterWiFi() {

  Serial.println("\n[WIFI] Initialisation...");

  if (!commandeAT("AT", "OK", 2000)) {
    Serial.println("[ERREUR] ESP8266 non detecte");
    return false;
  }

  commandeAT("ATE0", "OK", 2000);

  if (commandeAT("AT+CWJAP?",
                 String(WIFI_SSID),
                 2000)) {
    Serial.println("[WIFI] Deja connecte");
    return true;
  }

  String cmd = "AT+CWJAP=\"";
  cmd += WIFI_SSID;
  cmd += "\",\"";
  cmd += WIFI_PASSWORD;
  cmd += "\"";

  if (!commandeAT(cmd, "OK", 20000)) {
    Serial.println("[ERREUR] Connexion Wi-Fi echouee");
    return false;
  }

  Serial.println("[WIFI] Connexion reussie");
  return true;
}

// ========================================
// 9. MESURE DE LA TEMPERATURE
// ========================================

float lireTemperature() {

  int adc = analogRead(PIN_TEMP);

  rawTemp = adc;

  if (adc <= 0 || adc >= 1023) {
    Serial.println("[CAPTEUR] Erreur NTC");
    return NAN;
  }

  float resistance =
    R_FIXE * ((float)adc / (1023.0 - adc));

  float kelvin =
    1.0 / (
      (1.0 / T0) +
      (1.0 / BETA) * log(resistance / R0)
    );

  return kelvin - 273.15;
}

// ========================================
// 10. MESURE DE L'HUMIDITE
// ========================================

float lireHumidite() {

  // Activation de l'excitation
  digitalWrite(PIN_EXCITATION, HIGH);

  delay(20);

  int adc = analogRead(PIN_HUM);

  rawHum = adc;

  // Désactivation pour limiter la corrosion
  digitalWrite(PIN_EXCITATION, LOW);

  if (adc <= 2 || adc >= 1021) {
    Serial.println("[CAPTEUR] Valeur anormale humidite");
    return NAN;
  }

  float pourcentage =
    100.0 * (HUM_SEC - adc) /
    (float)(HUM_SEC - HUM_HUMIDE);

  return constrain(pourcentage, 0, 100);
}

// ========================================
// 11. AFFICHAGE DES MESURES
// ========================================

void afficherMesures() {

  Serial.println("\n========== MESURES SERRE ==========");

  Serial.print("Temperature brute : ");
  Serial.println(rawTemp);

  Serial.print("Humidite brute : ");
  Serial.println(rawHum);

  Serial.print("Temperature : ");

  if (isnan(temperature)) {
    Serial.println("ERREUR");
  } else {
    Serial.print(temperature, 2);
    Serial.println(" °C");
  }

  Serial.print("Humidite du sol : ");

  if (isnan(humidite)) {
    Serial.println("ERREUR");
  } else {
    Serial.print(humidite, 1);
    Serial.println(" %");
  }

  Serial.println("===================================");
}

// ========================================
// 12. TRANSMISSION AU CLOUD
// ========================================

bool envoyerCloud() {

  if (isnan(temperature) || isnan(humidite)) {
    Serial.println("[ERREUR] Mesures invalides");
    return false;
  }

  // Connexion TCP au serveur
  String connexion = "AT+CIPSTART=\"TCP\",\"";
  connexion += CLOUD_HOST;
  connexion += "\",";
  connexion += CLOUD_PORT;

  String resultat = "";

  if (!commandeAT(connexion, "CONNECT", 5000)) {
    Serial.println("[RESEAU] Connexion TCP echouee");
    return false;
  }

  // Construction du JSON
  char json[180];

  snprintf(
    json,
    sizeof(json),
    "{\"device_id\":\"%s\",\"temperature\":%.2f,"
    "\"humidite\":%.1f,\"temp_raw\":%d,\"hum_raw\":%d}",
    DEVICE_ID,
    temperature,
    humidite,
    rawTemp,
    rawHum
  );

  // Construction de la requete HTTP
  char requete[500];

  snprintf(
    requete,
    sizeof(requete),
    "POST %s HTTP/1.1\r\n"
    "Host: %s\r\n"
    "Content-Type: application/json\r\n"
    "X-API-Key: %s\r\n"
    "Content-Length: %u\r\n"
    "Connection: close\r\n\r\n"
    "%s",
    CLOUD_PATH,
    CLOUD_HOST,
    API_KEY,
    (unsigned int)strlen(json),
    json
  );

  unsigned int longueur = strlen(requete);

  // Demande d'envoi des donnees
  String cmd = "AT+CIPSEND=";
  cmd += longueur;

  if (!commandeAT(cmd, ">", 3000)) {
    Serial.println("[RESEAU] CIPSEND refuse");
    return false;
  }

  esp.print(requete);

  Serial.println("[CLOUD] JSON transmis :");
  Serial.println(json);

  resultat = lireReponse(5000);

  Serial.println("[CLOUD] Reponse HTTP :");
  Serial.println(resultat);

  commandeAT("AT+CIPCLOSE", "OK", 1000);

  // Verification du statut HTTP
  if (resultat.indexOf("200 OK") >= 0 ||
      resultat.indexOf("201 Created") >= 0 ||
      resultat.indexOf("204 No Content") >= 0) {

    Serial.println("[CLOUD] Transmission validee");
    compteurReussis++;
    return true;
  }

  Serial.println("[ERREUR] Reponse HTTP invalide");
  return false;
}

// ========================================
// 13. INITIALISATION GENERALE
// ========================================

void setup() {

  Serial.begin(9600);
  esp.begin(9600);

  pinMode(PIN_TEMP, INPUT);
  pinMode(PIN_HUM, INPUT);

  pinMode(PIN_EXCITATION, OUTPUT);

  digitalWrite(PIN_EXCITATION, LOW);

  // Watchdog : redemarrage si blocage
  wdt_enable(WDTO_8S);

  Serial.println("\nSYSTEME IOT TERRE VERTE TCHAD");
  Serial.println("Initialisation...");

  delay(1000);

  bool wifi = connecterWiFi();

  if (!wifi) {
    Serial.println("[ALERTE] Wi-Fi indisponible");
  }

  dernierCycle = millis();

  Serial.println("[SYSTEME] Initialisation terminee");
}

// ========================================
// 14. BOUCLE PRINCIPALE
// ========================================

void loop() {

  wdt_reset();

  if (millis() - dernierCycle >= INTERVALLE) {

    dernierCycle = millis();

    Serial.println("\n[NOUVEAU CYCLE]");

    // Acquisition
    temperature = lireTemperature();
    humidite = lireHumidite();

    // Affichage
    afficherMesures();

    // Transmission
    compteurEnvois++;

    bool resultat = envoyerCloud();

    if (!resultat) {
      Serial.println("[ALERTE] Echec de transmission");
    }

    // Statistiques
    Serial.print("Envois : ");
    Serial.println(compteurEnvois);

    Serial.print("Envois reussis : ");
    Serial.println(compteurReussis);

    float taux = 0;

    if (compteurEnvois > 0) {
      taux = 100.0 * compteurReussis /
             compteurEnvois;
    }

    Serial.print("Taux de reussite : ");
    Serial.print(taux, 2);
    Serial.println(" %");
  }
}
