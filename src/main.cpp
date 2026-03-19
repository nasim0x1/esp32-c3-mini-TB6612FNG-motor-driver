#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>

// ===== WIFI =====
const char* ssid     = "nasim";
const char* password = "12345678";

WebServer server(80);

// ===== MOTOR PINS ===== (unchanged)
#define STBY  4
#define AIN1  5
#define AIN2  6
#define PWMA  7
#define BIN1  8
#define BIN2  9
#define PWMB 10

#define CH_A 0
#define CH_B 1

void motorA(int speed, bool forward) {
  digitalWrite(AIN1, forward ? HIGH : LOW);
  digitalWrite(AIN2, forward ? LOW : HIGH);
  ledcWrite(CH_A, speed);
}

void motorB(int speed, bool forward) {
  digitalWrite(BIN1, forward ? HIGH : LOW);
  digitalWrite(BIN2, forward ? LOW : HIGH);
  ledcWrite(CH_B, speed);
}

void forward(int speed)  { motorA(speed, true);  }
void backward(int speed) { motorA(speed, false); }
void left()              { motorB(255, true);   }
void right()             { motorB(255, false);  }

void stopA() { digitalWrite(AIN1, LOW); digitalWrite(AIN2, LOW); ledcWrite(CH_A, 0); }
void stopB() { digitalWrite(BIN1, LOW); digitalWrite(BIN2, LOW); ledcWrite(CH_B, 0); }
void stopMotor() { stopA(); stopB(); }

// ===== API =====
void handleMove() {
  int ly = server.hasArg("ly") ? server.arg("ly").toInt() : 0;
  int rx = server.hasArg("rx") ? server.arg("rx").toInt() : 0;

  ly = constrain(ly, -100, 100);
  rx = constrain(rx, -100, 100);

  if (abs(ly) > 10) {
    int speed = map(abs(ly), 0, 100, 40, 255);
    ly > 0 ? forward(speed) : backward(speed);
  } else {
    stopA();
  }

  if (abs(rx) > 15) {
    rx > 0 ? right() : left();
  } else {
    stopB();
  }

  server.send(200, "application/json", "{\"ly\":" + String(ly) + ",\"rx\":" + String(rx) + "}");
}

// ===== WEB UI =====
void handleRoot() {
  String html = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1.0, maximum-scale=1.0, user-scalable=no, viewport-fit=cover">
  <meta name="mobile-web-app-capable" content="yes">
  <meta name="apple-mobile-web-app-capable" content="yes">
  <meta name="apple-mobile-web-app-status-bar-style" content="black-translucent">
  <meta name="theme-color" content="#2dd4bf">
  <link rel="manifest" href="/manifest.json">

  <title>Race</title>

  <style>
    :root {
      --bg: #0b1320;
      --panel: rgba(255,255,255,0.05);
      --line: rgba(255,255,255,0.15);
      --text: #f0f4ff;
      --accent: #2dd4bf;
      --stop: #ff7a59;
    }
    * { margin:0; padding:0; box-sizing:border-box; }
    html, body {
      width:100%; height:100%;
      overflow:hidden;
      touch-action: none;
      -webkit-tap-highlight-color: transparent;
      user-select:none;
      background:var(--bg);
      font-family:system-ui,sans-serif;
    }
    .app {
      height:100dvh;
      display:grid;
      grid-template-columns:1fr 1fr;
    }
    .zone {
      display:flex;
      flex-direction:column;
      justify-content:center;
      align-items:center;
      background:var(--panel);
      border:1px solid var(--line);
      color:var(--text);
      transition: all 0.1s;
    }
    .zone.active { background: rgba(45,212,191,0.25); }
    .value {
      font-size:8.5rem;
      font-weight:900;
      color:#777;
      line-height:0.9;
    }
    .value.active { color:var(--accent); }
    .value.stop { color:var(--stop); }
    .status {
      position:fixed;
      bottom:8px; left:50%;
      transform:translateX(-50%);
      background:rgba(0,0,0,0.65);
      padding:6px 16px;
      border-radius:20px;
      font-size:0.95rem;
      z-index:10;
      backdrop-filter:blur(5px);
    }
    .status strong { color:var(--accent); }
  </style>
</head>
<body>
  <div class="app">
    <div class="zone" id="throttleZone">
      <div class="value" id="throttleValue">0</div>
    </div>

    <div class="zone" id="turnZone">
      <div class="value" id="turnValue">—</div>
    </div>
  </div>

  <div class="status">
    <strong id="moveTxt">STOP</strong> | <strong id="turnTxt">—</strong>
  </div>

  <script>
    // Fullscreen + Wake
    async function goFull() { try { await document.documentElement.requestFullscreen(); } catch(e){} }
    async function wake() { try { await navigator.wakeLock.request("screen"); } catch(e){} }
    document.addEventListener("pointerdown", () => { goFull(); wake(); });

    if (screen.orientation?.lock) {
      screen.orientation.lock("landscape-primary").catch(()=>{});
    }

    const throttleZone = document.getElementById("throttleZone");
    const turnZone    = document.getElementById("turnZone");
    const throttleVal = document.getElementById("throttleValue");
    const turnVal     = document.getElementById("turnValue");
    const moveTxt     = document.getElementById("moveTxt");
    const turnTxt     = document.getElementById("turnTxt");

    let ly = 0, rx = 0;
    let lastLy = 999, lastRx = 999;
    let sending = false, queued = false;

    let throttleTouchId = null;
    let turnTouchId = null;
    let throttleStartY = null;
    let turnStartX = null;
    let lastThrottleTapTime = 0;

    const DOUBLE_TAP_DELAY = 300;   // ms
    const MOVE_THRESHOLD = 18;
    const MAX_SPEED_DISTANCE = 0.52;   // smaller = full speed reached sooner

    function updateUI() {
      const lvl = Math.round(ly / 20);
      throttleVal.textContent = lvl;
      turnVal.textContent = rx > 0 ? "R" : rx < 0 ? "L" : "—";

      throttleVal.className = "value" + (Math.abs(ly) > 15 ? " active" : "") + (ly === 0 ? " stop" : "");
      moveTxt.textContent  = ly > 15 ? "FWD" : ly < -15 ? "REV" : "STOP";
      turnTxt.textContent  = rx > 20 ? "R" : rx < -20 ? "L" : "—";
    }

    function send() {
      if (ly === lastLy && rx === lastRx) return;
      if (sending) { queued = true; return; }
      sending = true;
      fetch(`/move?ly=${ly}&rx=${rx}`, {cache:"no-store", keepalive:true})
        .catch(()=> { ly=0; rx=0; apply(); })
        .finally(() => {
          sending = false;
          lastLy = ly; lastRx = rx;
          if (queued) { queued = false; send(); }
        });
    }

    function apply() {
      updateUI();
      send();
    }

    // Throttle logic
    throttleZone.addEventListener("touchstart", e => {
      if (throttleTouchId !== null) return;
      const touch = e.touches[0];
      const now = Date.now();

      if (now - lastThrottleTapTime < DOUBLE_TAP_DELAY) {
        // Double tap → stop
        ly = 0;
        apply();
        throttleVal.classList.add("stop");
        setTimeout(() => throttleVal.classList.remove("stop"), 400);
        throttleTouchId = null;
        throttleStartY = null;
        lastThrottleTapTime = 0;
        e.preventDefault();
        return;
      }

      lastThrottleTapTime = now;
      throttleTouchId = touch.identifier;
      throttleStartY = touch.clientY;
      e.preventDefault();
    }, {passive:false});

    throttleZone.addEventListener("touchmove", e => {
      for (let touch of e.touches) {
        if (touch.identifier === throttleTouchId) {
          e.preventDefault();
          const dy = throttleStartY - touch.clientY;
          const dist = Math.abs(dy);

          if (dist > MOVE_THRESHOLD) {
            let norm = dy / (window.innerHeight * MAX_SPEED_DISTANCE);
            norm = Math.max(-1, Math.min(1, norm));
            ly = Math.round(norm * 100 / 5) * 5;
            apply();
          }
          return;
        }
      }
    }, {passive:false});

    function endThrottle(touchId) {
      if (throttleTouchId === touchId) {
        throttleTouchId = null;
        throttleStartY = null;
        // ly stays at last value - no reset!
      }
    }

    throttleZone.addEventListener("touchend", e => {
      for (let touch of e.changedTouches) {
        endThrottle(touch.identifier);
      }
    });

    throttleZone.addEventListener("touchcancel", e => {
      for (let touch of e.changedTouches) {
        endThrottle(touch.identifier);
      }
    });

    // Turn logic (resets on release)
    turnZone.addEventListener("touchstart", e => {
      if (turnTouchId !== null) return;
      const touch = e.touches[0];
      turnTouchId = touch.identifier;
      turnStartX = touch.clientX;
      e.preventDefault();
    }, {passive:false});

    turnZone.addEventListener("touchmove", e => {
      for (let touch of e.touches) {
        if (touch.identifier === turnTouchId) {
          e.preventDefault();
          const dx = touch.clientX - turnStartX;
          const dist = Math.abs(dx);

          if (dist > 28) {
            let norm = dx / (window.innerWidth * 0.42);
            norm = Math.max(-1, Math.min(1, norm));
            rx = Math.round(norm * 100 / 10) * 10;
            apply();
          }
          return;
        }
      }
    }, {passive:false});

    function endTurn(touchId) {
      if (turnTouchId === touchId) {
        turnTouchId = null;
        turnStartX = null;
        rx = 0;
        apply();
      }
    }

    turnZone.addEventListener("touchend", e => {
      for (let touch of e.changedTouches) {
        endTurn(touch.identifier);
      }
    });

    turnZone.addEventListener("touchcancel", e => {
      for (let touch of e.changedTouches) {
        endTurn(touch.identifier);
      }
    });

    // Safety
    document.addEventListener("touchend", e => {
      for (let touch of e.changedTouches) {
        if (touch.identifier === throttleTouchId) endThrottle(touch.identifier);
        if (touch.identifier === turnTouchId)    endTurn(touch.identifier);
      }
    });

    window.addEventListener("blur", () => { rx = 0; apply(); });
    document.addEventListener("visibilitychange", () => {
      if (document.hidden) { rx = 0; apply(); }
    });

    apply(); // init
  </script>
</body>
</html>
  )rawliteral";

  server.send(200, "text/html", html);
}

void handleManifest() {
  String json = R"rawliteral(
{
  "name": "Race",
  "short_name": "Race",
  "start_url": "/?fullscreen=1",
  "display": "fullscreen",
  "orientation": "landscape-primary",
  "background_color": "#0b1320",
  "theme_color": "#2dd4bf",
  "icons": [
    {"src": "https://via.placeholder.com/192?text=R","sizes": "192x192","type": "image/png"},
    {"src": "https://via.placeholder.com/512?text=R","sizes": "512x512","type": "image/png"}
  ]
}
  )rawliteral";
  server.send(200, "application/json", json);
}

// ===== SETUP =====
void setup() {
  Serial.begin(115200);
  pinMode(STBY, OUTPUT); digitalWrite(STBY, HIGH);
  pinMode(AIN1, OUTPUT); pinMode(AIN2, OUTPUT);
  pinMode(BIN1, OUTPUT); pinMode(BIN2, OUTPUT);

  ledcSetup(CH_A, 1000, 8); ledcAttachPin(PWMA, CH_A);
  ledcSetup(CH_B, 1000, 8); ledcAttachPin(PWMB, CH_B);

  WiFi.begin(ssid, password);
  while (WiFi.status() != WL_CONNECTED) { delay(400); Serial.print("."); }
  Serial.println("\nIP: " + WiFi.localIP().toString());

  server.on("/", handleRoot);
  server.on("/move", handleMove);
  server.on("/manifest.json", handleManifest);
  server.begin();
}

void loop() {
  server.handleClient();
}