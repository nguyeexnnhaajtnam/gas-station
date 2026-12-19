// Chân phần cứng. Số chân dưới đây là SỐ ARDUINO (Dxx), không phải số chân vật lý TQFP-100.
#pragma once
#include <Arduino.h>

// 1 = board SEENGATE thật (thạch anh 14.7456 MHz), 0 = Arduino Mega 2560 + shield/module W5500 (dev, 16 MHz).
// Truyền khi build: -DBOARD_SEENGATE=1
#ifndef BOARD_SEENGATE
#define BOARD_SEENGATE 0
#endif

#if BOARD_SEENGATE
  #if F_CPU != 14745600L
    #error "SEENGATE dùng thạch anh 14.7456 MHz: build với build.f_cpu=14745600L (xem firmware/README.md)"
  #endif
  #define PIN_ETH_CS     53   // PB0 (chân vật lý 19)
  #define PIN_SD_CS      49   // PL0 (chân vật lý 35)
  #define PIN_STATUS_LED -1   // [Unknown] chưa biết LED trên SEENGATE -> tắt
#else
  #define PIN_ETH_CS     10   // shield Ethernet W5500 chuẩn
  #define PIN_SD_CS      4    // khe SD trên shield
  #define PIN_STATUS_LED 13   // LED onboard Mega
#endif
// SPI phần cứng (cả hai board): SCK D52/PB1, MOSI D51/PB2, MISO D50/PB3. KHÔNG dùng D50..D53 cho việc khác.
#define PIN_SPI_SS_HW 53    // phải là OUTPUT để AVR ở chế độ SPI master

// Bus RS485 tới chip trụ — [Verified sơ đồ Mach_Master + chú xác nhận 2026-12-15]: MỌI trụ nằm trên MỘT bus = UART1.
//   UART1 PD2/PD3 (chân 45/46) -> opto 6N137 (U11/U12) -> MAX485 U13 -> trụ.
//   UART3 = bus RS485 #2 (U4), KHÔNG nối trụ -> firmware kệ. UART2 rảnh (header P9). UART0 = USB/debug.
// PUMP_BUS=2/3 chỉ còn để thử trên board khác; SEENGATE thật dùng 1.
#ifndef PUMP_BUS
#define PUMP_BUS 1
#endif
#if PUMP_BUS == 1
  #define PUMP_SERIAL  Serial1   // RX1 D19/PD2 (vật lý 45), TX1 D18/PD3 (vật lý 46)
  // DE/RE bus trụ — chốt từ NETLIST sơ đồ Mach_Master (2026-12-15): net Enable_1 -> Q4 (opto TLP521) -> DE/RE của
  // MAX485 U13. Enable_1 nối PAD 50 của MCU = PD7 = D38. Nhãn "PD6" trên sơ đồ là label ghi lệch (pad 50 và 70 bị ghi
  // sai, các pad khác khớp datasheet) -> tin SỐ PAD. KHÔNG phải D39/PG2 (lý luận "Enable_70" trước đây sai).
  // Vẫn xác nhận ở flash-test. Nếu bench cho thấy chân thật là PD6 (không có số Arduino trên Mega) -> build với
  // -DPUMP_DE_PORTD_BIT=6 (lái thẳng PORTD, xem rs485_pump.cpp).
  #ifndef PIN_RS485_DE
  #define PIN_RS485_DE 38        // PD7 (pad 50), net Enable_1
  #endif
#elif PUMP_BUS == 2
  #define PUMP_SERIAL  Serial2   // RX D17/PH0 (vật lý 12), TX D16/PH1 (vật lý 13) — trên SEENGATE là cổng RẢNH
  #ifndef PIN_RS485_DE
  #define PIN_RS485_DE 38        // PD7 (vật lý 50)
  #endif
#elif PUMP_BUS == 3
  #define PUMP_SERIAL  Serial3   // RX D15/PJ0 (vật lý 63), TX D14/PJ1 (vật lý 64) — trên SEENGATE là bus #2, không có trụ
  #ifndef PIN_RS485_DE
  #define PIN_RS485_DE 39        // PG2 (vật lý 70)
  #endif
#else
  #error "PUMP_BUS phải là 1, 2 hoặc 3"
#endif
// Mức logic chân DE khi PHÁT. DE đi qua opto TLP521 -> có thể bị ĐẢO -> [cần confirm ở flash-test].
// Dấu hiệu đảo: lúc rảnh MASTER chiếm bus (trụ không trả lời được), lúc gửi thì khung không ra. Build: -DPUMP_DE_TX_LEVEL=LOW
#ifndef PUMP_DE_TX_LEVEL
#define PUMP_DE_TX_LEVEL HIGH
#endif
#define PUMP_DE_RX_LEVEL (PUMP_DE_TX_LEVEL == HIGH ? LOW : HIGH)

// RTC = DS1307 (U9) [Verified sơ đồ 2026-12-15] trên I2C: SCL D21/PD0 (vật lý 43), SDA D20/PD1 (vật lý 44), @0x68.
#define RTC_I2C_ADDR 0x68
