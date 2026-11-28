#include <WiFiS3.h>
#include <Servo.h>

WiFiServer server(84);

//---------------------------------------------------------------------------
// Setup and definitions

const int trigPin = 4;
const int echoPin = 5;

Servo leftServo;
Servo rightServo;

const int WHEEL_SPEED = 150;      // 1500 us (neutral) +- WHEEL_SPEED
const int STOP_DIST = 40;         // stop distance to person
const int FRONT_CLEAR = 30;       // front analog readings closer than this are an obstacle
const int SIDE_CLEAR = 30;        // the same for the side sensors

const int NUM_SAMPLES = 9;
const int MEASURE_PINGS = 15;


enum RobotState { STATE_IDLE, STATE_MEASURE, STATE_DRIVE, STATE_AVOID_TURN, STATE_AVOID_PASS, STATE_TURN_BACK, STATE_ARRIVED, STATE_FAILED };
enum Obstacle { OBSTACLE_NONE, OBSTACLE_FRONT, OBSTACLE_LEFT, OBSTACLE_RIGHT, OBSTACLE_BOTH_SIDES };

RobotState state = STATE_IDLE;
unsigned long stateStart = 0;
unsigned long lastUpdate = 0;
unsigned long navStart = 0;
unsigned long lastWifiCheck = 0;

int leftDist = 0, midDist = 0, rightDist = 0, usDist = 0;
int leftSamples[NUM_SAMPLES], midSamples[NUM_SAMPLES], rightSamples[NUM_SAMPLES];
int sampleIndex = 0;
unsigned long lastRead = 0;
int pings[MEASURE_PINGS];
int pingCount = 0;
unsigned long lastPing = 0;

float personDist = 0;
bool personFound = false;

int obstacleCount = 0;
bool avoidLeft = true; 
bool turningLeft = true;
unsigned long blockedAt = 0;
long turned = 0;
unsigned long totalTurn = 0;
bool sideSeen = false;
unsigned long passedAt = 0;
float posX = 0;            
float posY = 0;
unsigned long turnBackTime = 0;


void setup() {
  Serial.begin(115200);
  analogReadResolution(10);
  pinMode(trigPin, OUTPUT);
  pinMode(echoPin, INPUT);         
  leftServo.attach(9);
  rightServo.attach(10);
  stopWheels();   
  connectWifi();
}

//-------------------------------------------------------------------------------
// Loop

void loop() {
  if (millis() - lastWifiCheck >= 500) {
    lastWifiCheck = millis();
    if (!wifiOk()) {
      if (isNavigating()) stopRobot(STATE_FAILED);
      connectWifi();
    }
  }
  handleClient();
  readSensors();
  updateState();
}



// --------------------------------------------------------
// Navigation state updating

void updateState() {
  unsigned long now = millis();
  unsigned long dt = now - lastUpdate;
  lastUpdate = now;
  unsigned long timeInState = now - stateStart;

  if (isNavigating() && now - navStart >= 90000) {
    stopRobot(STATE_FAILED);
    return;
  }

  switch (state) {
    case STATE_IDLE:
    case STATE_ARRIVED:
    case STATE_FAILED:
      stopWheels();
      break;

    case STATE_MEASURE:
      if (takePing(MEASURE_PINGS) && pingCount == MEASURE_PINGS) doneMeasuring();
      break;

    case STATE_DRIVE:
      handleDrive(dt);
      break;

    case STATE_AVOID_TURN:
      handleTurn(dt, timeInState);
      break;

    case STATE_AVOID_PASS:
      handlePass(dt, timeInState);
      break;

    case STATE_TURN_BACK:
      if (timeInState >= turnBackTime) startMeasuring();
      break;
  }
}

void startNavigation() {
  navStart = millis();
  obstacleCount = 0;
  personFound = false;
  startMeasuring();
}

void startMeasuring() {
  stopWheels();
  pingCount = 0;
  setState(STATE_MEASURE);
}


//------------------------------------------------------------------
// Action depending on analog distance measurement readings

void doneMeasuring() {
  int us = echoMedian(pings, MEASURE_PINGS);

  if (leftDist <= 2 || midDist <= 2 || rightDist <= 2 || (obstacleCount == 0 && us == 0 && midDist <= 150)) {
    stopRobot(STATE_FAILED);
    return;
  }

  updatePerson(us);
  pingCount = 0;
  usDist = us;
  setState(STATE_DRIVE);
}



//------------------------------------------------------------------
// Forward driving

void handleDrive(unsigned long dt) {
  if (personFound) {
    personDist -= 15.0 * dt / 1000.0;  
    if (personDist < 0) personDist = 0;
  }

  if (takePing(NUM_SAMPLES)) {
    usDist = echoMedian(pings, min(pingCount, NUM_SAMPLES));
    updatePerson(usDist);
  }
  bool usSeesPerson = usDist > 0 && isPerson(usDist, personDist);

  if (personFound && !usSeesPerson && midDist > personDist && isPerson(midDist, personDist)) {
    personDist = midDist;
  }

  if ((usSeesPerson && usDist <= STOP_DIST) || (midDist <= STOP_DIST && couldBePerson(midDist)) ||
      (personFound && personDist <= 10)) {
    stopRobot(STATE_ARRIVED);
    return;
  }

  Obstacle obstacle = checkObstacle(usDist);
  if (obstacle != OBSTACLE_NONE) avoidObstacle(obstacle);
  else forward();
}

void updatePerson(int us) {
  if (us > 0 && (!personFound || isPerson(us, personDist))) {
    personDist = us;
    personFound = true;
  }
}



//------------------------------------------------------------------
// driving around obstacle
void avoidObstacle(Obstacle obstacle) {
  if (obstacle == OBSTACLE_BOTH_SIDES || obstacleCount >= 6) {
    stopRobot(STATE_FAILED);
    return;
  }
  obstacleCount++;

  if (obstacle == OBSTACLE_LEFT) avoidLeft = false;
  else if (obstacle == OBSTACLE_RIGHT) avoidLeft = true;
  else avoidLeft = leftDist >= rightDist;

  posX = 0;
  posY = 0;
  turned = 0;
  totalTurn = 0;
  sideSeen = false;
  turningLeft = avoidLeft;
  setState(STATE_AVOID_TURN);
}

void handleTurn(unsigned long dt, unsigned long timeInState) {
  spin(turningLeft);
  turned += turningLeft ? (long)dt : -(long)dt;
  totalTurn += dt;
  if (totalTurn >= 3000) {
    stopRobot(STATE_FAILED);
    return;
  }

  if (midDist <= FRONT_CLEAR) blockedAt = millis();
  if (timeInState >= 110 && millis() - blockedAt >= 110) {
    passedAt = 0;
    forward();
    setState(STATE_AVOID_PASS);
  }
}


void handlePass(unsigned long dt, unsigned long timeInState) {
  float heading = radians(turned / 1000.0 * 140.0); 
  float step = 15.0 * dt / 1000.0;
  posX += step * cos(heading);
  posY += step * sin(heading);

  int obstacleSide = avoidLeft ? rightDist : leftDist;
  int otherSide = avoidLeft ? leftDist : rightDist;
  if (obstacleSide <= SIDE_CLEAR) sideSeen = true;   

  if (midDist <= FRONT_CLEAR) {
    turningLeft = avoidLeft;
    setState(STATE_AVOID_TURN);
    return;
  }
  if (obstacleSide <= SIDE_CLEAR && otherSide <= SIDE_CLEAR) {
    stopRobot(STATE_FAILED);
    return;
  }
  if (obstacleSide <= SIDE_CLEAR) {
    turningLeft = avoidLeft;
    setState(STATE_AVOID_TURN);
    return;
  }
  if (otherSide <= SIDE_CLEAR) {
    turningLeft = !avoidLeft;
    setState(STATE_AVOID_TURN);
    return;
  }

  if (passedAt == 0) {
    if ((sideSeen && timeInState >= 2000) || timeInState >= 3500) {
      passedAt = millis();
    }
  } else if (millis() - passedAt >= 1200) {
    turnBack();
  }
}

void turnBack() {
  float correction = 0;
  float ahead = personDist - posX;
  if (personFound && ahead > 20) {
    correction = degrees(atan2(-posY, ahead));
    personDist = sqrt(ahead * ahead + posY * posY);
  } else {
    personFound = false; 
  }
  long turnTime = -turned + (long)(correction * 1000.0 / 140.0);
  turnBackTime = labs(turnTime);
  spin(turnTime > 0);
  setState(STATE_TURN_BACK);
}

void stopRobot(RobotState newState) {
  stopWheels();
  setState(newState);
}

void setState(RobotState newState) {
  state = newState;
  stateStart = millis();
}

bool isNavigating() {
  return state != STATE_IDLE && state != STATE_ARRIVED && state != STATE_FAILED;
}

const char *statusText() {
  if (state == STATE_IDLE) return "IDLE";
  if (state == STATE_ARRIVED) return "ARRIVED";
  if (state == STATE_FAILED) return "FAILED";
  return "RUNNING";
}



//------------------------------------------------------------------
// person or obstacle
bool isPerson(int reading, float expected) {
  return fabs(reading - expected) <= 25;
}

bool couldBePerson(int reading) {
  return personFound && reading >= personDist - 25;
}

Obstacle checkObstacle(int us) {
  bool front = (midDist <= FRONT_CLEAR && !couldBePerson(midDist)) || (us > 0 && us <= FRONT_CLEAR && !couldBePerson(us));
  bool left = leftDist <= SIDE_CLEAR && !couldBePerson(leftDist);
  bool right = rightDist <= SIDE_CLEAR && !couldBePerson(rightDist);

  if (front) return OBSTACLE_FRONT;
  if (left && right) return OBSTACLE_BOTH_SIDES;
  if (left) return OBSTACLE_LEFT;
  if (right) return OBSTACLE_RIGHT;
  return OBSTACLE_NONE;
}





//------------------------------------------------------------------
// driving functions

void setWheels(int left, int right) {
  leftServo.writeMicroseconds(1500 + left);
  rightServo.writeMicroseconds(1500 - right);
}

void stopWheels() {
  setWheels(0, 0);
}

void forward() {
  setWheels(WHEEL_SPEED, WHEEL_SPEED);
}

void spin(bool left) {
  if (left) setWheels(-WHEEL_SPEED, WHEEL_SPEED);
  else setWheels(WHEEL_SPEED, -WHEEL_SPEED);
}

void turnFor(bool left, long ms) {
  if (state != STATE_IDLE) stopRobot(STATE_IDLE);
  spin(left);
  delay(ms);
  stopWheels();
}






//------------------------------------------------------------------
// distance sensor readings

//analog
int readUrm(int pin, int offset) {
  int dist = (analogRead(pin) * 520L + 511) / 1023;
  if (dist <= 2) return dist;
  return max(dist - offset, 3);
}

void readSensors() {
  if (millis() - lastRead < 35) return;
  lastRead = millis();

  leftSamples[sampleIndex] = readUrm(A5, 10);
  midSamples[sampleIndex] = readUrm(A3, 20);
  rightSamples[sampleIndex] = readUrm(A4, 10);
  sampleIndex = (sampleIndex + 1) % NUM_SAMPLES;

  leftDist = median(leftSamples, NUM_SAMPLES);
  midDist = median(midSamples, NUM_SAMPLES);
  rightDist = median(rightSamples, NUM_SAMPLES);
}

// digital
int ping() {
  digitalWrite(trigPin, HIGH);
  delayMicroseconds(10);
  digitalWrite(trigPin, LOW);
  int dist = pulseIn(echoPin, HIGH, 24000) * 0.0343 / 2 + 0.5;
  if (dist < 2 || dist > 400) return 0;
  return max(dist - 10, 1); 
}

bool takePing(int size) {
  if (millis() - lastPing < 70) return false;
  lastPing = millis();
  pings[pingCount % size] = ping();
  pingCount++;
  return true;
}

//medians

int median(const int values[], int count) {
  int sorted[MEASURE_PINGS];
  for (int i = 0; i < count; i++) sorted[i] = values[i];
  for (int i = 0; i < count - 1; i++) {
    for (int j = 0; j < count - 1 - i; j++) {
      if (sorted[j] > sorted[j + 1]) {
        int temp = sorted[j];
        sorted[j] = sorted[j + 1];
        sorted[j + 1] = temp;
      }
    }
  }
  return sorted[count / 2];
}

int echoMedian(const int values[], int count) {
  int echoes[MEASURE_PINGS];
  int n = 0;
  for (int i = 0; i < count; i++) {
    if (values[i] > 0) echoes[n++] = values[i];
  }
  if (n < 3) return 0;
  return median(echoes, n);
}





//------------------------------------------------------------------
// HTTP

void handleClient() {
  WiFiClient client = server.available();
  if (!client) return;

  client.setTimeout(100);
  String request = client.readStringUntil('\n');
  client.find("\r\n\r\n");
  int start = request.indexOf(' ') + 1;
  String path = request.substring(start, request.indexOf(' ', start));

  if (path.startsWith("/move/stop") || path.startsWith("/stop")) {
    stopRobot(STATE_IDLE);
    sendReply(client, 200, "STOPPED");
  } else if (path.startsWith("/move/left") || path.startsWith("/move/right")) {
    bool left = path.startsWith("/move/left");
    int i = path.indexOf("ms=");
    long ms = i < 0 ? 0 : path.substring(i + 3).toInt();
    if (ms < 20 || ms > 1500) {
      sendReply(client, 400, "Invalid movement duration");
    } else {
      turnFor(left, ms);
      sendReply(client, 200, left ? "LEFT movement complete" : "RIGHT movement complete");
    }
  } else if (path.startsWith("/move/navigate")) {
    if (!isNavigating()) startNavigation();   // a repeated call must not restart the run
    sendReply(client, 200, statusText());
  } else if (path.startsWith("/navigate/status")) {
    sendReply(client, 200, statusText());
  } else {
    sendReply(client, 404, "Unknown command");
  }
  client.stop();
}

void sendReply(WiFiClient &client, int code, String body) {
  client.print("HTTP/1.1 " + String(code) + (code == 200 ? " OK" : " Error") + 
                "\r\nContent-Type: text/plain\r\nContent-Length: " + String(body.length()) +
               "\r\nConnection: close\r\n\r\n" + body);
}


bool wifiOk() {
  return WiFi.status() == WL_CONNECTED && WiFi.localIP()[0] != 0;
}

void connectWifi() {
  while (!wifiOk()) {
    Serial.println("Connecting to Wi-Fi");
    WiFi.begin("REDACTED", "REDACTED");
    for (int i = 0; i < 40 && !wifiOk(); i++) delay(250);
  }
  server.begin();
  Serial.print("Arduino URL: http://");
  Serial.print(WiFi.localIP());
  Serial.println(":84");
}
