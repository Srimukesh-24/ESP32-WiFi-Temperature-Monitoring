# ESP32 WiFi Temperature and Humidity Monitoring using MQTT

## Project Overview
This project uses an ESP32 and DHT22 sensor to monitor temperature and humidity. The sensor readings are published to an MQTT broker over WiFi.

## Components Used
- ESP32
- DHT22 Temperature and Humidity Sensor
- Breadboard
- Jumper wires

## Circuit Connections

| DHT22 Pin | ESP32 Pin |
|---|---|
| VCC | 3V3 |
| DATA | GPIO 25 |
| GND | GND |

## Features
- Reads temperature and humidity every 2.5 seconds.
- Connects the ESP32 to WiFi.
- Automatically attempts to reconnect when WiFi disconnects.
- Publishes sensor readings to an MQTT broker.
- Stores readings in an offline buffer when MQTT publishing is unavailable.
- Publishes buffered readings after MQTT connection is restored.

## MQTT Configuration
- Broker: broker.emqx.io
- Port: 1883
- Topic: srimukesh/esp32/dht22
- Data format: JSON

Example MQTT message:

```json
{
  "temperature": 26.5,
  "humidity": 61.0
}
```

## How to Run
1. Open the project in Wokwi.
2. Start the ESP32 simulation.
3. The ESP32 connects to the Wokwi-GUEST WiFi network.
4. The DHT22 sensor readings are displayed in the Serial Monitor.
5. Temperature and humidity data are published to the MQTT broker.
6. If the connection is unavailable, readings are stored in the offline buffer and published after reconnection.

## Expected Output
The Serial Monitor displays:
- Temperature readings
- Humidity readings
- WiFi connection and reconnection status
- MQTT publishing status
- Offline buffer status

## Evidence
The `Task3-MQTT-Evidence.png` file contains the simulation output showing temperature, humidity, and successful MQTT publishing.

## Simulation
This project was developed and tested using the Wokwi ESP32 simulator.

## Author
Srimukesh
