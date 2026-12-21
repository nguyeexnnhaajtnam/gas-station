# Firmware SEENGATE (MASTER)

| Thư mục | Nội dung |
|---|---|
| `seengate/` | Firmware MASTER (ATmega2560 + W5500 + SD + RTC). Chỉ nạp cho MASTER, không nạp cho chip trụ. |
| `pump_sim/` | Chip-trụ giả (Arduino + MAX485) để test trên bàn. |
| `sdcard-sample/` | File mẫu chép vào thẻ SD. |

Bối cảnh và các quyết định: `CLAUDE.md` (§4/§14 giao thức — §14 là kết quả bắt gói thật 2026-12-19, §7b, §10).

## Module

| File | Việc |
|---|---|
| `board.h` | Chân phần cứng (số Arduino), chọn board và bus RS485 |
| `config.*` | Đọc cấu hình từ thẻ SD |
| `rs485_pump.*` | Driver khung `<addr lệnh>`: **mọi chi tiết byte nằm trong khối PROTOCOL** |
| `poller.*` | Quét các trụ, phát hiện giao dịch hoàn tất, sinh txid |
| `txqueue.*` | Hàng đợi trên SD (`/Q/NNNNNNNN.TXT`), bộ đếm seq (`/SEQ/PxxA/B.TXT`) |
| `uploader.*` | Gửi `POST /api/v1/ingest/transaction` qua W5500 |
| `rtc_clock.*` | DS1307 (I2C), dùng cho `finishedAt` và khởi tạo seq |

## Thẻ SD

```
/HETHONG/DEVICE.TXT     stationCode|apiKey        BẮT BUỘC (vd ST01|sg_xxx...)
/HETHONG/SOCOT.TXT      số trụ                    BẮT BUỘC
/HETHONG/MAXSLAVE.TXT   trần số trụ (16)          tùy chọn
/HETHONG/SERVER.TXT     host|port                 tùy chọn, mặc định trong config.h
/HETHONG/NET.TXT        ip|gateway|dns|subnet     không có = DHCP (chỉ dev). PRODUCTION: BẮT BUỘC IP tĩnh
/HETHONG/THONGTIN/SLAVExx.TXT  stt|tên NL|...     tùy chọn, lấy tên nhiên liệu
```
Firmware tự tạo `/Q/` (hàng đợi chính), `/BAD/` (giao dịch bị từ chối nhiều lần, xem bên dưới) và `/SEQ/` (bộ đếm).

Lấy `apiKey`: gọi `POST /api/v1/devices` với `{"stationCode":"ST01"}` (cần Bearer token đăng nhập).
Response có trường `deviceTxtFormat`: chép nguyên dòng đó vào `DEVICE.TXT`. Key chỉ hiện **một lần**.
Gọi lại endpoint này sẽ đổi key mới, khi đó phải sửa lại thẻ SD.

`stationCode` chỉ gồm `A-Z a-z 0-9 _`, tối đa 16 ký tự, **không có `-`** vì `-` dùng để phân cách txid.

### IP tĩnh cho production (CLAUDE.md §12.3)

DHCP của thư viện Ethernet **chặn** vòng quét trụ khi chờ, tới 6 s lúc boot và 2,5 s mỗi lần thử lại.
Mất mạng thì vòng quét sẽ đứng theo nhịp thử lại: 30 s, giãn dần tới 5 phút.
→ Ở trạm thật luôn dùng IP tĩnh. Làm **một lần** lúc lắp:
1. Để thẻ SD không có `NET.TXT`, khởi động, mở Serial 115200. Firmware in:
   ```
   mang: 192.168.1.57 (DHCP) -> ...
   mang: gateway 192.168.1.1  dns 192.168.1.1  subnet 255.255.255.0
   mang: DHCP chi dung luc lap dat. Mau NET.TXT (doi ip ra ngoai vung DHCP): 192.168.1.57|192.168.1.1|192.168.1.1|255.255.255.0
   ```
2. Chép dòng mẫu vào `/HETHONG/NET.TXT`, **đổi ip** sang một địa chỉ nằm ngoài vùng DHCP của router và chưa có máy nào dùng.
   Vd router cấp .100–.200 thì chọn .50.
3. Khởi động lại, Serial phải in `(tinh)`.

## Build

Cách nhanh trong repo này: arduino-cli 1.6.0 + core AVR 1.8.8 + Ethernet 2.0.2 + SD 1.3.0 đã cài sẵn trong `.tools/arduino-cli`.
```
./firmware/build.sh dev | seengate | sim        # file hex nằm trong .tmp/build-<tên>/
```
Lần build cuối (2026-12-21, v0.8.0, `arduino-cli compile -b arduino:avr:mega:cpu=atmega2560 --warnings all`):
flash 61.296 B / 253.952 B (24%), RAM toàn cục 4.839 B / 8.192 B (59%) — cả 2 biến thể dev và SEENGATE thật
(F_CPU 14,7456 MHz). Không cảnh báo trong code của mình; không dùng `String` ở đâu trong `firmware/seengate/`.

Build thủ công. Thư viện: `Ethernet` (≥2.0, tự nhận W5500), `SD`, `SPI`, `Wire`. Tất cả đều có sẵn trong Arduino IDE.

**Dev: Arduino Mega 2560 thường (16 MHz) + shield/module W5500** (ETH CS = D10, SD CS = D4)
```
arduino-cli core install arduino:avr
arduino-cli lib install Ethernet SD
arduino-cli compile -b arduino:avr:mega:cpu=atmega2560 firmware/seengate
```

**Board SEENGATE thật (14.7456 MHz)** (ETH CS = D53, SD CS = D49)
```
arduino-cli compile -b arduino:avr:mega:cpu=atmega2560 \
  --build-property build.f_cpu=14745600L \
  --build-property "compiler.cpp.extra_flags=-DBOARD_SEENGATE=1" \
  --build-property "compiler.c.extra_flags=-DBOARD_SEENGATE=1" \
  --output-dir build/seengate firmware/seengate
```
Nếu `BOARD_SEENGATE=1` mà F_CPU khác 14745600, việc build sẽ báo lỗi ngay (`#error`).
Bus trụ mặc định là **Serial1 (UART1)**: mọi trụ nằm trên một bus, theo sơ đồ Mach_Master và chú kỹ thuật đã xác nhận.
Hai thứ còn [cần confirm] ở lần nạp thử đầu tiên, chỉnh bằng extra_flags, không phải sửa code:
- `-DPIN_RS485_DE=<số Arduino>`: chân DE/RE của bus trụ. Mặc định **D38 = PD7** (pad 50, net Enable_1 → Q4 → U13, chốt từ netlist).
  - Nếu bench cho thấy chân thật là PD6 (không có số Arduino trên Mega): `-DPUMP_DE_PORTD_BIT=6`, firmware lái thẳng PORTD.
- `-DPUMP_DE_TX_LEVEL=LOW`: dùng nếu DE bị đảo qua opto TLP521 (Q4).
  - Dấu hiệu DE sai: MASTER không đẩy được khung ra bus, hoặc chiếm bus lúc rảnh làm trụ không trả lời được.
  - Dòng log đầu tiên khi boot in `bus=Serial1 DE=D38 phat=HIGH` để đối chiếu (hoặc `DE=PD6` khi dùng PORTD).

`-DPUMP_BUS=2|3` chỉ để thử trên board khác. Trên SEENGATE, UART2 để trống và UART3 là bus RS485 #2, không nối trụ.

## Nạp vào SEENGATE (USBasp qua P8)

```
avrdude -c usbasp -p m2560 -U flash:w:build/seengate/seengate.ino.hex:i
```
- Chip đang khóa (lock 0xFC). avrdude sẽ chip-erase trước khi ghi, nên lock bị xóa và **firmware cũ mất vĩnh viễn**.
  Chỉ nạp khi đã chấp nhận điều này. **Không nạp vào con bàn thử đang chạy.**
- hfuse 0xD8 bật BOOTRST (reset nhảy vào vùng bootloader). Nạp bằng USBasp thì vùng này trống,
  chip sẽ chạy trượt qua rồi vòng về địa chỉ 0, nên vẫn chạy được, chỉ trễ vài ms. Muốn gọn thì đặt hfuse = 0xD9 (tắt BOOTRST).
  Đừng đổi fuse khi chưa chắc chắn.

## Test trên bàn

1. Mega dev + W5500 + thẻ SD (chép `sdcard-sample/` ra thư mục gốc thẻ rồi sửa DEVICE.TXT và SERVER.TXT).
2. Một Arduino khác nạp `pump_sim`, nối bus qua 2 module MAX485 (A-A, B-B, GND chung).
   Bus của Mega dev giống SEENGATE: Serial1 (RX1 D19, TX1 D18), DE/RE D38.
3. Chạy backend local (profile `dev`). SERVER.TXT trỏ vào IP LAN của máy chạy backend, cổng 8080
   (mở cổng 8080 trên Windows Firewall cho mạng LAN).
4. Serial Monitor 115200 trên Mega: gõ `T 2026-12-04 20:30:00` để đặt giờ RTC, `S` để xem trạng thái,
   `R` để gửi lại `/BAD` ngay.
   Nếu không có module RTC thì `finishedAt` = null và backend dùng `receivedAt`.
5. Đối chiếu dòng `SALE` của pump_sim với `GET /api/v1/devices/ST99/transactions`.
6. Rút dây mạng, để pump_sim bán vài giao dịch, cắm lại: các giao dịch phải được gửi bù đủ, không trùng.
7. Đối soát: trong `pump_sim.ino` đặt `SIM_MISS_EVERY 3` rồi nạp lại. Cứ 3 lần bơm sẽ có 1 lần bơm "ẩn" 2 L mà MASTER không thấy.
   Trong vòng 15 phút, Serial phải in `!!! tru xx: MISSING ... lech ~2000 mL`.
   Sau đó `GET /api/v1/devices/{code}/reconciliation` phải có biên bản `MISSING`, và `GET /api/v1/devices` phải có cảnh báo `RECON_MISSING:n`.
   Thử mất điện: rút nguồn MASTER (giữ pump_sim chạy) vài phút rồi cắm lại -> biên bản `DOWNTIME_GAP` (hoặc `OK` nếu
   giao dịch đang hiển thị trên trụ đã bao hết lượng bơm lúc tắt).
   Muốn thử nhanh thì hạ `RECON_INTERVAL_MS` trong `poller.h` (ví dụ 60000).
8. Số chưa chốt: trong `pump_sim.ino` đặt `SIM_UNSETTLED_READS 1` (hoặc 2) rồi nạp lại.
   Ngay sau "xong", trụ giả trả số hụt 20đ (kiểu 19980 thay vì 20000).
   Giao dịch gửi lên backend phải là số **đúng** (dòng `SALE` của pump_sim), không bao giờ là số hụt.

## Mã lỗi LED khi khởi động (nháy lặp lại)

| Số nháy | Lỗi |
|---|---|
| 2 | Không đọc được thẻ SD |
| 3 | DEVICE.TXT hoặc SOCOT.TXT sai/thiếu |
| 4 | Không tạo được `/Q` hoặc `/SEQ` trên SD |

Khi đang chạy:

| LED | Ý nghĩa |
|---|---|
| Nháy chậm (1s) | Bình thường |
| Nháy nhanh (200ms) | Mất mạng hoặc còn giao dịch chưa gửi |
| **3 chớp nhanh mỗi 2 giây** | **Có giao dịch trong `/BAD`**, cần xem log hoặc cảnh báo trên server |

Trên SEENGATE chưa biết LED nằm ở chân nào nên phần LED đang tắt (`PIN_STATUS_LED -1`).
Cảnh báo vẫn đi qua heartbeat và log Serial.

## Giao dịch không bao giờ mất âm thầm

Đường đi của một giao dịch: **ghi `/Q` → POST → 2xx thì xoá**. Backend trả 2xx nghĩa là dữ liệu đã an toàn ở server:
hoặc đã lưu (có thể đã được chuẩn hoá), hoặc đã cách ly nguyên byte trong `device_ingest_quarantine`.
Backend không bao giờ trả 400 cho thiết bị đã xác thực.

Nếu vẫn bị 4xx (ví dụ relay HTTP cấu hình sai):
1. Thử lại 3 lần, có backoff.
2. Sau đó chuyển sang `/BAD/`. Ghi bản ở `/BAD` xong mới xoá bản ở `/Q`, và **không bao giờ xoá** khỏi `/BAD` khi chưa gửi được.
3. `/BAD` được thử lại mỗi 15 phút, mỗi lần một giao dịch, xoay vòng để không kẹt một món. Khi gửi thành công thì xả tiếp ngay.
   Lệnh Serial `R` để thử lại ngay.
4. Báo động:
   - Heartbeat mỗi 5 phút gửi `queued`/`bad` về `/api/v1/ingest/heartbeat`.
   - Server hiện cảnh báo `DEVICE_BADQ:n` trong `GET /api/v1/devices` và ghi log WARN `event=device.alert` mỗi 15 phút.
   - LED nháy kiểu riêng.
   - Dòng `!!! CANH BAO` trên Serial mỗi phút.

Server còn cảnh báo `SERVER_QUARANTINE` (payload bị cách ly, xem `GET /api/v1/devices/{code}/quarantine`),
`OFFLINE` (im lặng quá 15 phút), `BACKLOG` (hơn 100 giao dịch chờ) và `NEVER_SEEN`.

## Đối soát đồng hồ tổng (lớp 4)

Đây là lưới an toàn cho các giao dịch bị lỡ: 2 lần bơm sát nhau lọt giữa 2 lần poll, hoặc trụ bơm trong lúc MASTER mất điện.
Firmware không bao giờ im lặng khi số liệu không khớp.

**Cửa sổ**

Mỗi trụ có một cửa sổ đối soát:

- **Mở:** lúc trụ rảnh, MASTER đọc đồng hồ tổng (lệnh 7 — [Verified] CLAUDE.md §14, không phải lệnh 6 như giả thuyết cũ) làm mốc.
- **Trong cửa sổ:** cộng dồn số lít mọi giao dịch chốt được.
- **Đóng:** sau `RECON_INTERVAL_MS` (15 phút), lại lúc trụ rảnh, đọc đồng hồ tổng lần nữa rồi so sánh.

**Kết quả so sánh — giữ DẤU**

| Kết quả | Nghĩa |
|---|---|
| `MISSING` | Đồng hồ chạy nhiều hơn số lít đã ghi: **thiếu giao dịch, nghi mất tiền**. Gấp nhất. |
| `DOWNTIME_GAP` | Giống `MISSING`, nhưng cửa sổ vắt qua lúc MASTER tắt. |
| `EXCESS` | Ghi nhiều hơn đồng hồ (đếm dư). |
| `RESET` | Đồng hồ tụt, KHÔNG tạo giao dịch bù. Tụt < 1 L (`RECON_MINOR_DROP_ML`) = bình thường sau mất điện trụ (đồng hồ chỉ lưu lít chẵn, CLAUDE.md §14 mục 9) — log nhẹ. Tụt ≥ 1 L = RESET thật, log `!!!` rõ ràng hơn; nguyên nhân gốc (tổng ca bị reset? lỗi khác?) vẫn [Unknown], xem §14 mục 11. |
| `OK` | Khớp trong dung sai `RECON_TOL_*` (`fw_logic.h`). Cứ 4 cửa sổ khớp vẫn gửi 1 biên bản `OK` làm mốc dương. |

**Bền qua reboot và mất điện**

- Cửa sổ (mốc, Σ lít, số giao dịch, `windowIndex`) nằm chung bản ghi `/SEQ/PxxA|B.TXT` với seq.
- Bản ghi được ghi lại mỗi lần chốt giao dịch và mỗi lần đóng cửa sổ. Ghi luân phiên A/B theo `gen`, nên mất điện giữa lúc ghi vẫn còn bản trước.
- Boot lên mà cửa sổ còn mở thì đóng ngay ở lần rảnh đầu tiên. Lít chạy qua đồng hồ lúc MASTER tắt, nếu không có giao dịch tương ứng, sẽ ra `DOWNTIME_GAP`.
- Lần đầu đời (chưa có bản ghi, hoặc thẻ cũ định dạng 0.2/0.3) chỉ lấy mốc, không báo lệch giả.

**Khoá idempotent:** `reconId = <station>-<trụ>-W<windowIndex>`.

- `windowIndex` tăng dần và bền qua reboot. Thẻ mới thì khởi tạo theo giây RTC, giống seq.
- Hai lần lệch y hệt số liệu vẫn là 2 biên bản khác nhau.

**Trụ bận liên tục:** quá hạn thêm `RECON_MAX_EXTENSION_MS` (15 phút) mà trụ chưa rảnh thì **đóng cưỡng bức**.

- Thời điểm đóng: ngay sau một lần đọc giao dịch thành công khi trụ đang bơm.
- Lượng đang bơm bị trừ khỏi mốc và tính cho cửa sổ sau.
- Dung sai nới thêm `RECON_TOL_FORCED_ML` cho cả cửa sổ đóng cưỡng bức và cửa sổ mở theo.
- Biên bản gắn cờ `"forced":true`.

**Đường đi của biên bản:** ghi `/R` trên SD trước, rồi `POST /api/v1/ingest/reconciliation`.

- Ghi lỗi thì giữ nguyên cửa sổ, lần sau báo độ lệch cộng dồn.
- Server phân loại thành các cảnh báo:
  - `RECON_MISSING:n`: gấp.
  - `RECON_EXCESS:n`
  - `RECON_REVIEW:n`: reset, hoặc trạng thái lạ.
  - `RECON_QUARANTINE:n`: biên bản hỏng JSON.
- Xem biên bản: `GET /api/v1/devices/{code}/reconciliation`.
- Đánh dấu đã xử lý: `POST /api/v1/devices/{code}/reconciliation/{id}/resolve {"note":"..."}`. Payload bị cách ly có endpoint tương tự `/quarantine/{id}/resolve`.

**Ngưỡng làm tròn — KHÔNG bù sai số đo (firmware 0.8.0, CLAUDE.md §14.15 mục 1):** màn hình trụ làm tròn 0,01 L
nhưng đồng hồ tổng đo theo mL, nên mỗi giao dịch chốt có vài mL lệch KHÔNG PHẢI mất tiền (dữ liệu thật: 16 mL / 2
giao dịch, 1 mL / 1 giao dịch). `withinRoundingBudget(w, diffMl)` (`fw_logic.h`/`.cpp`) so `|diffMl|` với
`RECON_ROUNDING_ML_PER_SALE(20) × w.sales` — NGƯỠNG RIÊNG, độc lập với `RECON_TOL_*` ở trên (dung sai đó dành cho
biên bản đối soát, chỉ +5 mL/giao dịch, có thể bị sai số làm tròn thật vượt qua nếu nhiều giao dịch nhỏ dồn 1 cửa
sổ). Gọi trước `commitGapFill()` ở cả `gapCheckNow()` (nhánh "immediate") và `closeWindow()` (nhánh `DOWNTIME_GAP`
"boot") — trong ngưỡng thì chỉ log, không tạo giao dịch bù (do đó cũng không có Telegram), không ảnh hưởng tới
việc gửi biên bản đối soát bình thường. Tính lại từ `w.sales`/`diffMl` hiện có mỗi lần gọi (không có "dư tích
luỹ" riêng) nên không cộng dồn sai số qua nhiều cửa sổ — cửa sổ mới luôn mở lại bằng `startTotal` = đồng hồ tổng
VỪA đọc được.

**Lớp 2-3 — giao dịch BÙ (firmware 0.7.0, CLAUDE.md §14 mục 11.2/14.13/14.14)**

Gặp lệnh 3 trả lời "vừa xong" (`x2`) nhưng tiền/lít toàn `;` (giao dịch vừa hiển thị bị xoá vì giao dịch mới bắt
đầu trước khi master kịp đọc, CLAUDE.md §14 mục 8) — hoặc đồng hồ tổng vẫn lệch NGAY sau một lần chốt bình
thường (double-miss) — firmware đọc đồng hồ tổng **NGAY**, không đợi cửa sổ 15 phút. Một trụ KHÔNG hiển thị gì
cả sau khi mất điện (bơm xong rồi màn hình đã về rảnh) vẫn được bù, chỉ chậm hơn: nhánh `DOWNTIME_GAP` trong
`closeWindow()` (lịch đóng cửa sổ định kỳ, sau khi trụ đã có ít nhất 1 lần đọc bình thường kể từ boot) cũng gọi
`commitGapFill(..., "boot")`.

- Giá/khối lượng tham khảo lấy từ ảnh chụp lần đọc "đang bơm" (`status[1]='8'`) gần nhất còn nhớ của trụ đó
  (`last18`) khi có; nếu chưa từng thấy trụ "đang bơm" trong phiên này (vd phát hiện ngay lúc boot) thì dùng giá
  đọc được lúc khởi động (`bootPrice`) — khối lượng THẬT của giao dịch bù luôn là chênh đồng hồ tổng (chính xác
  hơn ảnh chụp, vì đồng hồ có độ phân giải 1 mL còn màn hình lệnh 3 chỉ có 2 số lẻ).
- Ảnh chụp "đang bơm" (khi có) đi kèm làm **metadata của CHÍNH giao dịch bù** (`"gapFill":true,"gapReason":
  "immediate"|"boot","gapMeta":{"lastActiveAmount":...,"lastActiveVolume":...}`) — KHÔNG tạo giao dịch riêng.
  Backend (từ V7, §14.14) đọc và lưu các field này; `deviceTxId` dùng chung bộ đếm seq với giao dịch thường nên
  không bao giờ trùng/gộp. Giao dịch bù còn kích cảnh báo Telegram NGAY (không đợi gộp 15 phút như
  `DeviceAlertMonitor`) — xem backend §14.14 mục 3.
- Cửa sổ đối soát được cộng dồn lít của giao dịch bù (như một giao dịch bình thường) nên lần đóng cửa sổ kế tiếp
  không báo lại đúng phần đã bù.
- Đồng hồ tổng tụt (RESET) khi đang kiểm tra: KHÔNG bù (không đủ cơ sở suy lượng đã bơm), chỉ ghi log.
- Mọi dữ liệu ghi SD trước khi chốt giao dịch BÙ hay thường đều được ĐỌC LẠI để tự xác nhận đã thật sự nằm trên
  thẻ (`verifyWritten()` trong `txqueue.cpp`) — `File::close()` của thư viện SD tự `sync()` nhưng trả về `void`,
  không có cách nào qua API biết `sync()` có thành công không; xem CLAUDE.md §14.14 mục 1.
- Test minh hoạ 3 kịch bản: `firmware/test/test_integration.cpp` —
  `replay_capture_20261219_double_sale_with_wiped_first_txn` (capture thật, lý do "immediate"),
  `reboot_mid_window_recovers_hidden_sale_as_gap_fill_txn` (mất điện, vẫn còn giao dịch hiện trên màn hình),
  `reboot_with_no_displayed_sale_still_recovers_gap_via_scheduled_close` (mất điện, không còn gì hiển thị, lý
  do "boot"), `silent_sd_corruption_detected_by_readback_not_acked_early` (SD ghi lỗi âm thầm).
  Ngưỡng làm tròn: `replay_real_rounding_noise_94450_vs_94466_no_gap_fill`,
  `replay_real_rounding_noise_13706_vs_137061_no_gap_fill` (đúng 2 số liệu thật, 0 giao dịch bù),
  `rounding_noise_breaches_old_recon_tolerance_but_not_new_rounding_budget` (chứng minh ngưỡng mới thật sự cần
  thiết, không chỉ trùng với dung sai đối soát cũ).

**Chưa làm**

- Số đếm riêng (`PUMP_HAS_COUNTER`) đang tắt vĩnh viễn: lệnh 7 giả thuyết cũ (số đếm) THỰC RA là đồng hồ tổng
  (CLAUDE.md §14) — hạ tầng số đếm vẫn còn (`reconcile()` biết xử lý khi có), nhưng CHƯA có ứng viên lệnh nào
  khác để bật lên. Nếu tìm được lệnh số đếm thật: số đếm tăng nhiều hơn số giao dịch đã chốt cũng tính là `MISSING`.
- Tắt hẳn đối soát: `EXTRA="-DPUMP_HAS_TOTALIZER=0"`.

## Logic chốt giao dịch / chống trùng

- Chỉ chốt khi trụ **chuyển** sang trạng thái xong (`TXN_STATUS_DONE`) và tiền > 0.
- **Đọc-kép xác nhận (§12.2, 0.5.0).** Lần đọc "xong" đầu tiên chưa được chốt.
  - MASTER đọc lại trụ đó **ngay**, không đợi vòng sau.
  - Chỉ chốt khi `READ_CONFIRM_COUNT` (2) lần đọc liên tiếp giống hệt nhau (tiền, lít). Chốt bằng số của lần đọc cuối.
  - Đây là cách chữa 19980/20000 (đọc phải số chưa chốt); quét nhanh hơn không chữa được.
  - Đọc `READ_CONFIRM_MAX_TRIES` (5) lần mà số vẫn nhảy, hoặc trụ không trả lời: **không chốt**, trả trạng thái cũ.
    Vòng quét sau thử lại từ đầu. Giao dịch không mất vì trụ vẫn hiển thị nó.
  - Đang xác nhận mà trụ đã bơm lần mới: chốt số đã thấy (dù chưa xác nhận) còn hơn mất cả giao dịch.
    Serial in `chot khong kip xac nhan`, heartbeat đếm vào `unsettled`.
  - Đang xác nhận mà giao dịch bị **xoá** (`;`, không phải số mới) trước khi có lần đọc nào để chốt: không còn
    gì để xác nhận thêm — đi thẳng sang giao dịch BÙ bằng đồng hồ tổng (xem mục "Lớp 2-3" ở phần đối soát).
  - Đồng hồ tổng (lệnh 7) cũng đọc-kép như vậy trước khi đóng cửa sổ đối soát.
    Ngoại lệ là đóng cưỡng bức lúc trụ đang bơm: đồng hồ đang chạy nên không thể khớp, phần đó đã có bù lượng đang bơm và dung sai nới.
  - Sau "xong" bao lâu số mới đứng là [cần confirm ở capture]; chỉnh 2 hằng số trên trong `fw_logic.h`.
    `READ_CONFIRM_COUNT 1` = tắt, quay về hành vi 0.4.0.
- Lần đọc đầu sau khi khởi động: chốt nếu thấy giao dịch đã xong mà fingerprint (tiền+lít — khung thật không có
  trường giờ, CLAUDE.md §14) khác giao dịch đã chốt cuối cùng. Trường hợp này là trụ bơm xong đúng lúc MASTER
  đang khởi động lại. Ở lần cài đặt đầu tiên, giao dịch cuối đang hiển thị trên trụ sẽ được gửi một lần.
  Trước khi vào vòng quét này, MASTER đọc giá + đồng hồ tổng (chỉ để log) của từng trụ — xem `Phase::BootPrice`/
  `Phase::BootTotal` trong `poller.cpp`.
- **Ack `S<digit>` của trạng thái "xong" (`x2`) chỉ gửi SAU KHI đã ghi SD thành công** (`commit()`/
  `commitGapFill()` trong `poller.cpp`) — tránh xác nhận với trụ rồi lỡ mất dữ liệu nếu ghi SD thất bại giữa chừng.
- `deviceTxId = <stationCode>-<trụ 2 số>-<seq>`. seq tăng 1 mỗi giao dịch.
  Khi chưa có bộ đếm (thẻ mới hoặc thẻ bị format), seq khởi tạo bằng **số giây tính từ năm 2000 theo RTC**,
  nên luôn lớn hơn mọi seq cũ và không trùng txid đã gửi.
- Thứ tự ghi: hàng đợi SD trước, sau đó mới lưu seq. Nếu mất điện giữa hai bước, lần sau sẽ chốt lại đúng txid đó
  và backend tự bỏ trùng.

## Giao thức: đã chốt bằng capture thật (2026-12-19, review 2026-12-20) — CLAUDE.md §14

Nghe bus RS485 trong vali demo (master gốc SEENGATE + 1 trụ thật), đối chiếu từng gói với màn hình trụ. Khối
PROTOCOL trong `pump_protocol.h` (và bản sao trong `pump_sim.ino`) giờ là **[Verified]**, không còn giả thuyết:
- 115200 baud 8N1 (không phải 9600); địa chỉ 1 chữ số (không đệm 0), **tối đa 8 trụ (địa chỉ 1-8)**; MỌI câu
  hỏi có hậu tố `S<digit>`.
- Lệnh 3 trả `addr[1] tien[8] lit[8] trangThai[2]` — tien/lit đảo ngược (đơn vị trước), `':'` = vị trí trống,
  lít CỐ ĐỊNH 2 số lẻ. KHÔNG có `dauCham`/giờ như giả thuyết cũ (đó là bố cục của source 2022 Slave_ESP, giao
  thức không chạy qua RS485) — tuy vậy `status[0]` đúng là CÙNG VỊ TRÍ BYTE với biến `daucham` trong source đó
  (tên trùng, ý nghĩa KHÔNG còn trùng vì lít đã cố định 2 số lẻ).
- Lệnh 7 = đồng hồ tổng LÍT (9 chữ số, đơn vị mL) — KHÔNG phải lệnh 6 như giả thuyết cũ. Lệnh 6 chưa thấy trong
  log, vẫn [Unknown] hoàn toàn.
- Lệnh 4 = giá, 5 chữ số, thứ tự bình thường.
- **Whitelist lệnh gửi: chỉ 3/4/7.** Lệnh 2/8/9 (ghi giá/tổng ca/giờ theo source 2022) bị **CẤM TUYỆT ĐỐI** —
  chính sách an toàn, áp dụng bất kể có xác nhận được ý nghĩa thật trên bản master mới hay không (`isSendableCmd()`
  trong `pump_protocol.h`, chặn ở `PumpBus::request()`).

**Còn mở** (xem CLAUDE.md §14 mục 11 để biết đầy đủ):
- Trụ địa chỉ ≥ 10 (trạm > 9 trụ, nếu có) đánh địa chỉ thế nào — `formatAddr`/`PumpBus` xử lý đối xứng theo suy
  đoán, chưa có gói thật xác nhận. "Tối đa 8 trụ" ở trên chỉ là cảnh báo mềm (`PUMP_COUNT_SOFT_MAX`), không ép cứng.
- Ý nghĩa đầy đủ của `S<digit>` ở lệnh 4/lệnh 7 (master gửi) — firmware mới luôn gửi mặc định, không mô phỏng
  hành vi gốc ở 2 lệnh này. Riêng thao tác "đọc lệnh 7 ngay sau x9" ("Total+9") chưa có log nào bắt được; đã
  thêm log raw khi ack chuyển sang trạng thái đặc biệt để đợt capture sau tự bắt được, không cần code riêng.
- `status[0]` (chữ số đầu của trạng thái 2 ký tự) — tên biến đã rõ (`daucham`), GIÁ TRỊ vẫn chưa rõ nghĩa.
- Trạng thái `x7` = nhấc vòi/xin bơm? Bảng mã trạng thái đầy đủ ngoài 0/2/7/8/9.
- Lệnh 6 là gì; lệnh 7 có reset theo ca không; theo vòi hay gộp cả trụ.

## Kiểm tra gói tin với backend (không cần phần cứng)

`firmware/tools/replay_ingest.sh` gửi **đúng từng byte** firmware gửi: cùng format string với `poller.cpp`,
`uploader.cpp` và `seengate.ino`, header và body là 2 lần write trên cùng một TCP socket, chỉ đọc dòng trạng thái.
**Sửa format JSON/header trong firmware thì phải sửa cả script này.**
```
bash firmware/tools/replay_ingest.sh localhost 8080 <apiKey> ST99 1 123 'RON 95-III' 21500 5.581 120000 2026-12-04T20:30:00+07:00
RAW_BODY='{hong' bash firmware/tools/replay_ingest.sh localhost 8080 <apiKey> ST99      # mô phỏng file SD hỏng
HEARTBEAT=1 BAD=2 bash firmware/tools/replay_ingest.sh localhost 8080 <apiKey> ST99     # heartbeat
RECON=1 bash firmware/tools/replay_ingest.sh localhost 8080 <apiKey> ST99 1 7 MISSING 12345678 12347081 14030 12031 1999 2   # biên bản đối soát: thiếu 2 L
```
Kết quả 2026-12-04, firmware 0.2.0 với backend V3:

| Trường hợp | Kết quả |
|---|---|
| Thường | 200, lưu |
| Gửi trùng | 200, không thêm bản ghi |
| Tên nhiên liệu ANSI | 200, sửa ký tự lỗi và ghi chú |
| Lít 4 số lẻ | 200, làm tròn 3 số lẻ và ghi chú |
| JSON hỏng, body rỗng | 200, cách ly trên server |
| Heartbeat `bad=2` | Cảnh báo `DEVICE_BADQ:2` |
| Sai key | 401 |

## Unit test logic (trên máy tính, không cần phần cứng)

Phần logic thuần đã tách khỏi Serial/SD/Ethernet/RTC. Firmware và test dùng **cùng một mã nguồn**, không có bản sao:

| File | Nội dung |
|---|---|
| `pump_protocol.*` | Khối PROTOCOL, `FrameReader` (gom khung `<...>`), `parseTxn`/`parsePrice`/`formatScaled`/`peekStatus`/`isSendableCmd` |
| `fw_logic.*` | Chốt giao dịch (`evaluateReading`), seq, txid, chuẩn hoá, JSON, giao dịch BÙ (`buildGapTxn`/`buildGapTxnJson`), header HTTP, phân loại mã HTTP |
| `clock_time.*` | Tính toán giờ (`parse`, `secondsSince2000`, `formatIso`); phần I2C nằm ở `rtc_clock.*` |

```
bash firmware/test/run_tests.sh                     # g++/clang++ (ASan+UBSan); Windows không có g++ -> MSVC (ASan)
SYNTAX_ONLY_AVR=1 bash firmware/test/run_tests.sh   # chỉ kiểm cú pháp logic thuần bằng avr-g++, KHÔNG chạy test
```
Runner build và chạy 3 chương trình: `test_logic`, `test_integration` (cấu hình mặc định), `test_integration_de_low`
(`PUMP_DE_TX_LEVEL=LOW`, DE đảo qua opto). In `TAT CA XANH` / `CO TEST DO`, exit code ≠ 0 nếu có test đỏ.
(Trước 2026-12-19 có thêm biến thể `PUMP_HAS_COUNTER=1` — bỏ vì lệnh 7 giả thuyết cũ [số đếm] THỰC RA là đồng
hồ tổng [Verified §14], không còn ứng viên lệnh nào để bật cờ này lên test cho có ý nghĩa.)

### Test tích hợp state machine (`test/test_integration.cpp` + `test/host/`)

- Chạy **code thật** của `poller`, `uploader`, `rs485_pump`, `txqueue`, `config`, `rtc_clock`, `log` trên phần cứng giả.
  `seengate.ino` không được biên dịch; `boot()` trong test dựng lại `setup()`.
- `test/host/` chứa Arduino core giả, chỉ những gì code gọi, build với `-DHOST_TEST` và đặt trước trên include path:
  - `millis()` là đồng hồ do test tua.
  - Bus RS485 nối vào trụ giả. Trụ giả có mô hình (bơm, đồng hồ tổng, số đếm) và có thể nạp sẵn phản hồi theo từng lệnh.
  - SD là thư mục tạm, txqueue ghi/đọc thật. Có thể giả lập ghi lỗi theo tiền tố đường dẫn.
  - DS1307 giả nói đúng thanh ghi BCD.
  - Backend HTTP giả, idempotent theo `deviceTxId` như backend thật. Có thể cho sập mạng (connect chặn đúng timeout rồi lỗi) hoặc mất phản hồi.
- Mỗi test chạy một tiến trình riêng. `SEENGATE_IT_VERBOSE=1` in log Serial của firmware.
  Muốn chạy 1 test: `.tmp/firmware-test/test_integration <tên>`.
- Không phủ (để test trên phần cứng): int 16-bit của AVR, timing/điện RS485, quirk W5500/SD/FAT, watchdog/RAM.
  Giao thức (`pump_protocol.h`) giờ đã [Verified] bằng capture thật (CLAUDE.md §14) — trụ giả nói đúng định dạng
  đó — nhưng timing/điện thật và các mục còn [Unknown] (địa chỉ ≥ 10, ý nghĩa đầy đủ `S<digit>`...) vẫn chỉ kiểm
  được trên phần cứng thật.
Giá trị kỳ vọng (giây tính từ năm 2000, giá suy ra) được tính độc lập bằng Python, không lấy từ chính code đang test.
