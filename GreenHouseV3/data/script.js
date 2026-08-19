/**
 * GreenHouse V3 — dashboard client (gauges + WebSocket)
 *
 * Copyright (c) 2025–2026 DIODAC ELECTRONICS / iSystem Development
 * License: MIT — see repository LICENSE
 * Contact: diodac.electronics@gmail.com
 */

let socket;
let useWebSocket = false;

// ✅ Define Canvas Gauges
let tempGauge, humGauge, airGauge, moistGauge, waterGauge;

function updateDashboard(data) {
  document.getElementById("clock").textContent = data.cl;

  // ✅ Update Status Indicators
  document.getElementById("heater").className = data.ht ? "indicator on" : "indicator off";
  document.getElementById("humidifier").className = data.hu ? "indicator on" : "indicator off";
  document.getElementById("pump").className = data.p ? "indicator on" : "indicator off";
  document.getElementById("light").className = data.l ? "indicator on" : "indicator off";
  document.getElementById("fan").className = data.f ? "indicator on" : "indicator off";
  document.getElementById("alarm").className = data.al ? "indicator on" : "indicator off";

  // ✅ Update Gauges (with 1 decimal place)
  tempGauge.value = parseFloat(data.t).toFixed(1);  
  humGauge.value = parseFloat(data.h).toFixed(1);
  airGauge.value = parseFloat(data.a).toFixed(1);
  moistGauge.value = parseFloat(data.m).toFixed(1);
  waterGauge.value = parseFloat(data.w).toFixed(1);
}

function fetchData() {
  fetch("/data")
    .then(response => response.json())
    .then(data => updateDashboard(data))
    .catch(error => console.error("Fetch Error:", error));
}

function connectWebSocket() {
  const wsScheme = window.location.protocol === "https:" ? "wss" : "ws";
  socket = new WebSocket(wsScheme + "://" + window.location.hostname + ":81/");
  
  socket.onopen = function () {
    console.log("WebSocket Connected");
    useWebSocket = true;
  };
  
  socket.onclose = function () { 
    console.log("WebSocket Disconnected - Switching to HTTP fetch...");
    useWebSocket = false;
    setTimeout(connectWebSocket, 5000);
  };
  
  socket.onmessage = function (event) {
    let data;
    try {
      data = JSON.parse(event.data);
      updateDashboard(data);
    } catch (e) {
      console.error("WebSocket JSON Parse Error:", e);
    }
  };
}

// ✅ Initialize Needle Gauges After Page Load
document.addEventListener("DOMContentLoaded", () => {
  tempGauge = new RadialGauge({
    renderTo: "tempGauge",
    width: window.innerWidth > 500 ? 250 : 180,  // Responsive width
    height: window.innerWidth > 500 ? 250 : 180, // Responsive height
    units: "°C",
    minValue: 0,
    maxValue: 40,
    majorTicks: ["0", "5", "10", "15", "20", "25", "30", "35", "40"],
    highlights: [{ from: 30, to: 40, color: "rgba(255, 0, 0, .5)" }],
    colorPlate: "#222",
    needleType: "arrow",
    animationDuration: 1000,
    valueBox: false,
    valueText: "",
  }).draw();

  humGauge = new RadialGauge({
    renderTo: "humGauge",
    width: window.innerWidth > 500 ? 250 : 180,
    height: window.innerWidth > 500 ? 250 : 180,
    units: "%",
    minValue: 0,
    maxValue: 100,
    majorTicks: ["0", "20", "40", "60", "80", "100"],
    highlights: [{ from: 70, to: 100, color: "rgba(50, 200, 50, .5)" }],
    colorPlate: "#222",
    needleType: "arrow",
    animationDuration: 1000,
    valueBox: false,
    valueText: "",
  }).draw();

  airGauge = new RadialGauge({
    renderTo: "airGauge",
    width: window.innerWidth > 500 ? 250 : 180,
    height: window.innerWidth > 500 ? 250 : 180,
    units: "PPM",
    minValue: 400,
    maxValue: 1000,
    majorTicks: ["400", "600", "800", "1000"],
    highlights: [{ from: 800, to: 1000, color: "rgba(200, 50, 50, .5)" }],
    colorPlate: "#222",
    needleType: "arrow",
    animationDuration: 1000,
    valueBox: false,
    valueText: "",
  }).draw();

  moistGauge = new RadialGauge({
    renderTo: "moistGauge",
    width: window.innerWidth > 500 ? 250 : 180,
    height: window.innerWidth > 500 ? 250 : 180,
    units: "%",
    minValue: 0,
    maxValue: 100,
    majorTicks: ["0", "20", "40", "60", "80", "100"],
    highlights: [{ from: 40, to: 80, color: "rgba(50, 150, 250, .5)" }],
    colorPlate: "#222",
    needleType: "arrow",
    animationDuration: 1000,
    valueBox: false,
    valueText: "",
  }).draw();

  waterGauge = new RadialGauge({
    renderTo: "waterGauge",
    width: window.innerWidth > 500 ? 250 : 180,
    height: window.innerWidth > 500 ? 250 : 180,
    units: "%",
    minValue: 0,
    maxValue: 100,
    majorTicks: ["0", "20", "40", "60", "80", "100"],
    highlights: [{ from: 20, to: 100, color: "rgba(50, 150, 250, .5)" }],
    colorPlate: "#222",
    needleType: "arrow",
    animationDuration: 1000,
    valueBox: false,
    valueText: "",
  }).draw();
  
  connectWebSocket();
  setInterval(() => {
    if (!useWebSocket) fetchData();
  }, 2000);
});
