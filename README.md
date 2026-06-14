# ESP32 Context-Aware Kitchen Safety System

This project contains the design, wiring, firmware, and deployment strategy for a **Context-Aware Kitchen Safety System** built on an ESP32. By using a **PIR Motion Sensor** to track whether someone is in the kitchen, the system dynamically changes its Gas and Flame thresholds. 

This prevents false alarms from normal heat/gas/flame while someone is cooking (**Occupied** state), while boosting sensitivity to the maximum to immediately trigger a forced alarm and turn on the **Exhaust/Cooling Fan (via Relay)** if a leak or fire occurs when the room is empty (**Unoccupied** state).

---

## 1. Wiring Guide

Below is the connection mapping for the ESP32 DOIT DEVKIT V1 and system modules.

| Component | Pin Name | ESP32 Pin | Wire/Connection Note |
| :--- | :--- | :--- | :--- |
| **MQ-2 Gas Sensor** | VCC | **VIN** (5V) | The sensor heater requires 5V to function. |
| | GND | **GND** | Ground connection. |
| | AO (Analog) | **D34** (GPIO 34) | Gas level analog read (0 - 4095). |
| | DO (Digital) | *Unused* | Controlled via code logic. |
| **Flame Sensor** | VCC | **VIN** (5V) or **3V3**| Powers the infrared photodiode. |
| | GND | **GND** | Ground connection. |
| | AO (Analog) | **D35** (GPIO 35) | Flame analog light read (0 - 4095). |
| | DO (Digital) | *Unused* | Controlled via code logic. |
| **PIR Motion Sensor** | VCC | **3V3** (or **VIN**) | Connect to 3.3V or 5V depending on module spec. |
| | GND | **GND** | Ground connection. |
| | OUT (Digital) | **D25** (GPIO 25) | High (3.3V) when motion is detected, Low otherwise. |
| **2-Channel Relay** | VCC | **VIN** (5V) | Relays require 5V to switch the coils. |
| | GND | **GND** | Ground connection. |
| | IN1 | **D14** (GPIO 14) | Digital trigger (Exhaust Fan control). |
| **Warning LED** | Anode (+) | **D13** (GPIO 13) | Connect in series with a **220Ω - 330Ω resistor**. |
| | Cathode (-) | **GND** | Ground connection. |
| **Active Buzzer** | Positive (+) | **D27** (GPIO 27) | Digital pin to sound the alarm. |
| | Negative (-) | **GND** | Ground connection. |

> [!CAUTION]
> **Relay Fan Safety:** Always power your exhaust fan with low voltage DC (e.g. 5V/12V DC fan) from an external battery/adapter. Do not wire household 110V/220V AC mains voltage unless supervised by a qualified instructor, as AC mains is lethal.

---

## 2. Blynk Web Console Dashboard Setup

Set up your Blynk console to match the updated system inputs and outputs:

1. **Modify Template Datastreams:**
   * Go to **Developer Zone** -> **Templates** -> **Quickstart Template** -> **Datastreams** tab.
   * Configure the following two Virtual Pins:
     * **`V0` (Gas Level)**: Type **Integer**, range `0` to `4095`. (Used to display current gas reading).
     * **`V1` (System Status)**: Type **String**. (Used to display text: `"SAFE (Occupied)"`, `"SAFE (Unoccupied)"`, `"GAS LEAK!"`, or `"FIRE DETECTED!"`).
2. **Add Custom Events (Push Notifications):**
   * Go to the **Events** tab of the template.
   * Add the following events (match the Event Codes exactly):
     1. **Fire Event**:
        * Event Name: `Fire Warning`
        * Event Code: `fire_alert`
        * Type: `Critical`
        * Notifications: Enable push notifications.
     2. **Gas Event**:
        * Event Name: `Gas Leak Warning`
        * Event Code: `gas_alert`
        * Type: `Critical`
        * Notifications: Enable push notifications.
3. **Web Dashboard Widget Design:**
   * Drag a **Gauge** widget and link it to **`V0`** (Gas Level). Set range to `0` - `4095`.
   * Drag a **Label (Value Display)** widget and link it to **`V1`** (System Status). Make it large so you can read the status text clearly.
   * Click **Save and Apply** in the top right.

---

## 3. Dynamic Thresholds & Context-Aware Logic

The system dynamically swaps thresholds depending on the PIR sensor state:

### Sensitivity Comparison

| Sensor | State: **Occupied** (PIR = HIGH) | State: **Unoccupied** (PIR = LOW) |
| :--- | :--- | :--- |
| **Gas Threshold** | **`2000`** (Low sensitivity - prevents false alarm from cooking) | **`1000`** (High sensitivity - alerts immediately on tiny leaks) |
| **Flame Threshold** | **`800`** (Low sensitivity - ignores stove flames unless extreme) | **`2000`** (High sensitivity - triggers alarm on any fire light) |
| **System Status (V1)** | `"SAFE (Occupied)"` | `"SAFE (Unoccupied)"` |

### Emergency Protocol
If the reading exceeds the **currently active threshold** (e.g. gas goes above 1000 while unoccupied, or above 2000 while occupied):
1. **Relay is turned ON** immediately (Cooling/Exhaust fan turns on to clear gas and heat).
2. **Buzzer and LED** are turned ON continuously.
3. **Push notification** is sent to the phone (Blynk app).

---

## 4. Calibration & Adjustment Guidelines

### MQ-2 Gas Sensor
* **Tuning:** If you need to fine-tune the gas limits, edit the constants in `src/main.cpp`:
  * `GAS_LIMIT_OCCUPIED = 2000;`
  * `GAS_LIMIT_UNOCCUPIED = 1000;`

### Analog Flame Sensor
* **Theory:** Analog flame sensors output high values (`3000` to `4095`) in clean, normal lighting, and **drop to lower values** (`<1000`) when fire is detected.
* **Tuning:** If the flame sensor is triggering false alarms in normal daylight, adjust:
  * `FLAME_LIMIT_UNOCCUPIED = 2000;` (decrease it to e.g. `1500` or `1200` to make it less sensitive to daylight).

### PIR Motion Sensor
* **TIME Potentiometer (Orange screw on PIR):** Turn **fully counter-clockwise** to set the hold time to the minimum (~3 seconds). This ensures the system instantly registers when the kitchen becomes "Unoccupied" for quick testing.
