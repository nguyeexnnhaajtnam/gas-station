# SEENGATE firmware + Backend ingest — Project Context (handoff)

Nhãn độ tin cậy: [Verified] kiểm chứng trực tiếp · [Reported] khách cung cấp · [Inference] suy luận · [Unknown] chưa rõ.

## 1. Mục tiêu dự án

Hệ quản lý cây xăng thay thế dần hệ SeenPro cũ.

- Trạm chạy tốt: vẫn đẩy về seenpro; backend này crawl data về (adapter read-only + `rescue_seenpro.py`).
- Trạm/thiết bị lỗi: nạp firmware mới cho board SEENGATE (MASTER), đẩy giao dịch thẳng về backend này.

## 2. Phần cứng SEENGATE (MASTER) — [Verified]

- MCU: ATmega2560, signature 0x1E 0x98 0x01. Thạch anh 14.7456 MHz → `F_CPU = 14745600`.
- Chip hiện trạng: lock = 0xFC (khóa đọc). Fuse lfuse 0xFF / hfuse 0xD8 / efuse 0xFD. JTAG tắt.
- Mạng: W5500 Ethernet (SPI), dây RJ45 → router trạm → internet. KHÔNG WiFi trong deploy.
- Nạp firmware: USBasp qua jack P8 (phi chuẩn), 5 dây — MOSI→P8.7, MISO→P8.3, SCK→P8.9, RST→P8.1, GND→P8.5; jumper 5V.
- Dev trên Arduino Mega 2560 mới, KHÔNG nạp vào con bàn thử (đang khóa + đang chạy).

## 3. Kiến trúc hệ thống — [Reported, khách xác nhận 2026-12-04]

```
Cò bơm + màn hình --> CHIP TRỤ BƠM (slave, 1 cổng RS485) --RS485 trực tiếp--> CHIP MASTER (SEENGATE, ATmega2560+W5500) --Ethernet--> router --internet--> server
```

- Chip trụ bơm: đọc cò bơm + chạy màn hình. KHÔNG đụng tới.
- MASTER đọc THẲNG chip trụ qua RS485 — không có bo trung gian.
- Mỗi trạm 1 MASTER quản nhiều trụ (tối đa 16, SOCOT cấu hình). [Reported]
- Internet chỉ ở MASTER (W5500). [Reported]

**FIRMWARE MỚI CHỈ NẠP CHO MASTER (SEENGATE). Không nạp cho chip trụ bơm.**

## 4. Giao thức đọc trụ qua RS485 — [Verified in source + khách xác nhận khung]

Khung ASCII: `< [địa chỉ] [mã lệnh] [data] >`. KHÔNG phải Modbus.

| Mã | Chức năng | Gửi | Trả về |
|---|---|---|---|
| 3 | Đọc giao dịch | `<addr 3>` | `< tien[8] lit[8] dauCham[1] trangThai[1] thoiGian[12] >` |
| 4 | Đọc giá | `<addr 4>` | `< gia[5] >` (ký tự 2–6) |
| 6 | Đọc tổng lít | `<addr 6>` | 9 ký tự, vị trí 2–10 |
| 7 | Đọc tổng ca | `<addr 7>` | 9 ký tự |
| 2 | Ghi giá | `<addr 2 [giá]>` | chứa `OK2` |
| 8 | Ghi tổng ca | `<addr 8 [data]>` | báo nhận |
| a | Đọc thời gian | `<addr a>` | 6 ký tự |

Nguồn: SEENPRO-...zip cũ (Slave_ESP/*.ino — code slave↔cò bơm). Zip này KHÔNG có trong repo.

[Unknown] quan trọng: giao thức master↔chip-trụ qua RS485 KHÔNG có trong source 2022 (hồi đó master↔slave đi WiFi). Khung `<addr+lệnh>` là giả thuyết mạnh (khách xác nhận khung "xóa số → data → dừng" = `<...>`) — phải nghe 1 lần đường RS485 giữa MASTER và trụ thật (USB-RS485) để chốt byte trước go-live (kế hoạch §7d). Đây là giao thức riêng của SeenPro, KHÔNG phụ thuộc hãng trụ. Không chặn việc viết code: build theo giả thuyết + simulator, confirm sau.

## 5. Format thẻ SD (deploy thật) — [Verified] từ 2 dump thật

Nguồn: `docs/SEENGATE_SD` + dump con TEST "HETHONG.rar" (2026-12-05, "CUA HANG XD TOAN TEST", 16 slot / 12 cột — file rar KHÔNG có trong repo).

**PHÁT HIỆN QUAN TRỌNG:** thẻ SD của MASTER chỉ lưu CONFIG + TÓM TẮT mỗi trụ, KHÔNG lưu lịch sử từng giao dịch. Lịch sử chi tiết hồi xưa nằm ở server seenpro → mất mạng/mất điện = mất chi tiết. Đây là điểm chết hệ cũ và là lý do firmware mới lưu hàng đợi TỪNG giao dịch trên SD (§7b). KHÔNG port layout cũ.

- `/HETHONG/`: `MAXSLAVE.TXT=16`, `SOCOT.TXT=12`, `THEME.TXT=light`
- `/HETHONG/THONGTIN/MASTER.TXT`: `tên CH|địa chỉ|ĐT|fax|MST|` (vd `CUA HANG XD TOAN TEST||||`)
- `/HETHONG/THONGTIN/SLAVExx.TXT`: `stt|tên NL|kiểu cột|ký hiệu|serial|` (vd `07|RON 95-III|SEEN-T2|PDM 218-2013|937483907|`; cột 01=DO 0,001S-V, 02/06=DO 0,05S-II, còn lại RON 95-III)
- `/MAC/MASTER.TXT` + `/MAC/SLAVExx.TXT`: `NA:TE:TE:TE:TE:xx` = mã hoá địa danh, KHÔNG phải MAC thật, KHÔNG duy nhất → không dùng làm danh tính (§7.0).
- `/HETHONG/MABOM/SLAVExx/`: `NEWCODE NUMS TOTAL TIME LOSTCODE .TXT` = tóm tắt/bookkeeping mỗi trụ, KHÔNG phải log giao dịch.
  - NEWCODE = mã giao dịch mới nhất · NUMS = số đếm(?) · TOTAL = tổng(?) · TIME = giờ · LOSTCODE = mã bị MẤT.
  - Ý nghĩa chính xác CHƯA chốt (cả 2 dump đều rỗng — máy test/demo). Nhưng có LOSTCODE + NEWCODE ⇒ hệ cũ đánh MÃ tuần tự mỗi lần bơm + theo dõi mã bị lỡ → nền cho cơ chế chống mất §7b. Cần dump từ trạm chạy thật để thấy giá trị.
- `kiểu cột=SEEN-T2`, `ký hiệu=PDM 218-2013`: nhiều khả năng là nhãn SEEN + số kiểm định đo lường, không phải hãng phần cứng gốc [Inference].

## 6. Backend (repo này) — Spring Boot 3.5 / Java 25 + Angular + Postgres

- Modular monolith: `vn/gasstation/<module>/{api,application,domain}`; mỗi module có Provider interface, implementation hiện tại là SeenPro (`app.data-source=seenpro`).
- `integration/seenpro`: adapter CHỈ ĐỌC (parse HTML seenpro). Chưa có endpoint nhận data từ thiết bị.
- Model giao dịch: `pumpcode/domain/PumpCodeHistory` = pumpCode, dispenser, fuelType, unitPrice, volume, amount, finishedAt, customer, invoiceStatus, invoiceNumber.

### 6.1. Quan hệ dữ liệu: Công ty → Trạm

```
Company(id, name, code, phone, email, status)          // chủ vận hành trạm = "khách hàng" của SeenPro
   └── Station(id, companyId, code, name, phone, email)
         ├── Customers        // người MUA xăng (hóa đơn) — KHÁC Company
         ├── Pumps / Tanks / FuelPrices
         └── PumpCodeHistory  // giao dịch
```

Resolve từ thiết bị: stationId → Station → Station.companyId → Company. Payload ingest không cần companyId.

## 7. VIỆC CẦN LÀM

### 7.0. Danh tính thiết bị — BẮT BUỘC

- Mỗi SEENGATE có stationId duy nhất + apiKey bí mật trong `/HETHONG/DEVICE.TXT` = `stationId|apiKey`. Firmware đọc lúc boot.
- Mỗi POST: stationId trong body, apiKey trong header `X-Api-Key`. Backend tra stationId, verify apiKey, từ chối nếu sai.
- deviceTxId = `<stationId>-<dispenser>-<pumpCode>` → không trùng giữa các trạm.
- KHÔNG dùng MAC W5500 làm danh tính.
- Thêm trạm mới = sửa config SD + đăng ký stationId+apiKey ở backend. Không biên dịch lại firmware.

### 7a. Backend — device-ingest API

```
POST /api/v1/ingest/transaction
Header: X-Api-Key: <khóa bí mật của trạm>
{
  "stationId":"ST01","dispenser":"01","pumpCode":"000123",
  "deviceTxId":"ST01-01-000123",
  "fuelType":"DO 0,001S-V","unitPrice":18600,"volume":6.45,
  "amount":120000,"finishedAt":"2026-12-04T01:11:00+07:00"
}
-> 200 {"ok":true}   // trùng deviceTxId -> vẫn 200, bỏ qua (idempotent)
-> 401 nếu X-Api-Key sai / không khớp stationId
```

Bảng `device_transaction` (unique deviceTxId); `device_credential` (stationId → apiKey hash, map Station).

### 7b. Firmware — ATmega2560 (`firmware/seengate/`)

Mục tiêu: poll từng trụ qua RS485 → phát hiện giao dịch HOÀN TẤT → sinh txid → lưu SD trước → POST backend. Mất mạng không mất data. Viết mới, KHÔNG port code cũ.

**NGUYÊN TẮC CODE — 2 TẦNG (tránh viết lại):**

- **TẦNG LÕI [CHỐT — code ngay]:** hàng đợi SD, lưu từng giao dịch TRƯỚC khi gửi, uploader idempotent, bộ đếm seq, đối soát, khung test + simulator. Không phụ thuộc protocol trụ.
- **TẦNG PROTOCOL TRỤ [STUB — điền SAU capture §7d]:** mọi thứ "đọc gì từ trụ" (khung giao dịch, số đếm, đồng hồ tổng, mã, trạng thái). Interface rõ, giá trị tạm bằng `#define`, simulator trả giả. KHÔNG hard-code theo giả thuyết như thể đã chắc — capture xong chỉ điền tầng này, lõi không đụng.

- Board Arduino Mega 2560, `F_CPU = 14745600UL`. Thư viện Ethernet (W5500), SD, SPI. RAM 8KB → không dùng String, dùng char[] cố định.
- Chân: xem §10 (số Arduino đã quy đổi).
- RS485 tới trụ: **Serial1 (UART1)**, một bus cho mọi trụ — [Verified sơ đồ + chú, §13]. DE = **D38/PD7** (netlist, §13.3); xác nhận ở flash-test. Mức DE [cần confirm] (`PUMP_DE_TX_LEVEL`).

Cấu trúc:

```
firmware/seengate/
  seengate.ino        // setup() + loop()
  config.h/.cpp       // đọc DEVICE.TXT, SOCOT.TXT, danh sách trụ; BACKEND_URL
  rs485_pump.h/.cpp   // driver khung <addr+lệnh>, timeout, DE/RE; offset field là hằng số
  txqueue.h/.cpp      // hàng đợi store-and-forward trên SD + bộ đếm seq
  uploader.h/.cpp     // POST JSON qua EthernetClient
  simulator/pump_sim.ino  // chip-trụ giả (Arduino + MAX485)
```

- `readTransaction(addr, Txn&)`: gửi `<addr 3>`, parse theo vị trí ký tự, false nếu timeout/khung hỏng.
- trangThai "đang bơm"/"xong": [Reported] 584=bắt đầu, 253=kết thúc, CHƯA chắc → `#define`.
- Chốt giao dịch chỉ khi chuyển active→done và tien > 0; seq tăng dần bền qua reboot.
- Queue: ghi SD TRƯỚC khi upload; 200 → xóa; lỗi → giữ, thử lại sau.
- Uploader: HTTP viết tay, timeout 2–3s, 200 = ok. DHCP hoặc IP tĩnh cấu hình được.

**rs485_pump — bổ sung đọc tổng/đếm (TẦNG PROTOCOL, [cần confirm] §7d):**

- `bool readCounter(uint8_t addr, uint32_t& count)` — số lần bơm luỹ kế của trụ (ứng viên: lệnh 7).
- `bool readTotalizer(uint8_t addr, uint32_t& totalLit)` — tổng lít tích luỹ (ứng viên: lệnh 6), để tính ngược lượng lần bị lỡ.
- Cả 2: `#define` chọn lệnh + offset, simulator trả giả.

**loop() — ưu tiên CHỐNG MẤT, không chỉ đổi trạng thái:**

```
mỗi ~300ms, round-robin addr = 1..socot:
    readTransaction(addr, t); readCounter(addr, cnt); readTotalizer(addr, totLit)   // 2 cái sau [cần confirm]
    N = cnt - lastCnt[addr]
    if N >= 1:
        gia = readPrice(addr)
        commit(addr, cnt, t.tien, t.lit, gia, finishedAt)          // lần ĐANG thấy
        if N >= 2:                                                 // lỡ N-1 lần -> tính NGƯỢC, không bỏ
            missLit = (totLit - lastTot[addr]) - t.lit
            commitReconstructed(addr, N-1, missLit, missLit*gia)   // cờ reconstructed=true, giờ xấp xỉ
    lastCnt[addr] = cnt; lastTot[addr] = totLit
    processOneQueued()
```

- commit / commitReconstructed đều qua txqueue (ghi SD TRƯỚC).
- txid ưu tiên dùng số đếm của TRỤ (`stationId-addr-cnt`) nếu có. Không có số đếm → nextSeq cục bộ.
- Trụ KHÔNG có số đếm → fallback active→done + đối soát đồng hồ tổng cuối ca. Giữ cả 2 nhánh sau `#define`.

**Cơ chế chống mất 4 lớp** [thiết kế; phần dựa trụ cần confirm]:

1. Poll khéo: trụ đang bơm → hỏi dày hơn.
2. Đọc số đếm mỗi vòng → luôn phát hiện lỡ (nhảy số).
3. Tính ngược từ đồng hồ tổng → khôi phục tiền/lít lần lỡ (hệ cũ không có). Ví dụ: trước tổng=100k/count=5; sau thấy lần mới 24k, tổng=136k/count=7 → N=2, lần lỡ = (136−100)−24 = 12k.
4. Đối soát cuối ca: Σ bản ghi = Δ đồng hồ tổng; lệch → cảnh báo, KHÔNG im lặng.

**CÂN ĐỐI CÔNG SỨC:** double-miss là edge-case hiếm tự tìm ra, KHÔNG phải triệu chứng khách báo. Bug khách báo = đè data → đã chữa bằng txid duy nhất + lưu SD trước. → Làm lớp 4 trước, chạy thật đo tần suất lỡ, CÓ bằng chứng mới hoàn thiện lớp 2–3. Đừng mạ vàng trước khi capture.

**Yêu cầu CHỐT cho lớp 4 — review 2026-12-05 (lớp 4 đã code, phải vá):**

1. **Giữ DẤU độ lệch.** Số đã ghi < đồng hồ = THIẾU data (gấp, nghi mất tiền). Số đã ghi > đồng hồ = đếm dư. Trường dữ liệu và cảnh báo phải tách 2 hướng, không gộp thành |delta|.
2. **Bền qua reboot + bắt MẤT ĐIỆN** (đúng cái khách than "cứ bị ngắt"):
   - Lưu tổng lít xuống SD mỗi lần đóng cửa sổ (1 số/trụ).
   - Boot lên, lần đọc tổng đầu tiên > giá trị đã lưu → có lít bơm lúc MASTER tắt → đẻ biên bản `downtime_gap` đúng lượng đó.
   - Chưa có giá trị lưu (lần đầu đời) → re-baseline, KHÔNG báo lệch giả.
3. **Khoá idempotent biên bản** = stationCode + addr + windowIndex (windowIndex tăng dần, bền qua reboot). KHÔNG dùng station+addr+delta (2 lần lệch giống hệt → nuốt mất cái sau).
4. **Trụ bận liên tục:** cửa sổ phải có max-extension. Quá hạn mà trụ chưa rảnh → đóng cưỡng bức ở nhịp an toàn gần nhất, định nghĩa rõ. Tránh cửa sổ treo vô hạn.
5. **Nếu capture ra lệnh 6 = tổng CA** (reset mỗi ca) → REDESIGN: cửa sổ = ca, đóng đúng lúc reset, đối soát Σ sales trong ca vs tổng ca trước reset. KHÔNG để mỗi ca đẻ 1 RESET (alert fatigue: 12 trụ × 2–3 ca/ngày). RESET hiện tại chỉ là tạm.
6. (nên có) Định kỳ gửi snapshot đồng hồ tổng kể cả khi KHỚP → backend có mốc dương để đối chiếu độc lập với báo cáo ca/POS.
7. (nên có) Biên bản bị cách ly (JSON hỏng) phải đếm/hiện được, không cách ly im lặng.
8. TODO backend: endpoint đánh dấu biên bản `resolved` (hiện phải sửa tay DB).

**Thứ tự làm:** (1) config SD + LED boot → (2) rs485_pump interface + simulator (counter/totalizer trả giả) → (3) txqueue → (4) uploader → (5) ghép loop + đối soát đồng hồ tổng (lớp 4) → (6) capture thật §7d rồi điền tầng protocol + hoàn thiện lớp 2–3.

### 7c. Tùy chọn giữ seenpro

Khuyến nghị: firmware chỉ gửi backend này; backend chuyển tiếp lên seenpro khi cần (cần format POST thật của `upload4.php`/`synclog.php` — bắt bằng Wireshark).

### 7d. Kế hoạch capture RS485 — [VIỆC ƯU TIÊN KẾ TIẾP]

- Con SEENGATE test (dump §5, rỗng, là MASTER) = bench target an toàn để nạp firmware thử + nghe "nửa câu hỏi" (master phát gì ra bus) tại bàn. "Nửa câu trả lời" (trụ đáp gì) cần trụ thật đang bơm → ra trạm hoặc nhờ bơm thử.
- Set up: USB–RS485 đấu song song A/B (nghe thụ động, KHÔNG phát), logger ghi raw byte + mốc thời gian ra file.

7 bước bơm thử:

1. Nghe ~1 phút lúc rảnh → nhịp poll, danh sách địa chỉ, baud/parity.
2. Bơm 1 lần tới số tròn (vd 2.00L / 50.000đ), ghi giờ → map byte khung giao dịch.
3. Bơm 5 lần cùng 1 trụ → trường nào +1 mỗi lần = số đếm; tổng lít tăng đúng lượng bơm = đồng hồ tổng + độ phân giải.
4. Bơm 2 lần thật nhanh sát nhau → đo dwell (trụ giữ "xong" bao lâu) + số đếm có bắt cả 2 không.
5. Bơm 2 vòi khác nhau (nếu có) → tổng gộp hay tách theo vòi.
6. Đổi ca (nếu canh được) → tổng nào reset về 0 (tích luỹ vs tổng ca).
7. Soi toàn bộ lệnh master gửi → có lệnh mang tham số số (đọc theo mã) không; nghi có thì thử gửi (con test / ngoài giờ).

5 câu PHẢI trả lời sau buổi capture:

1. Lệnh 6 là tổng tích luỹ (không reset) hay tổng ca?
2. Tổng có bao giờ reset, reset kiểu gì?
3. Độ phân giải tổng lít (0.01L hay số nguyên)?
4. Tổng theo từng vòi hay gộp cả trụ?
5. Lệnh 7 ("tổng ca") là TIỀN hay SỐ ĐẾM lần bơm?

Câu lớn nhất: trụ có đọc lại giao dịch cũ theo mã không? CÓ → nâng lên "đồng bộ sổ". Hỏi khách/hãng song song.

## 8. ⚠️ Bảo mật — xử lý trước khi push

- `rescue_seenpro.py`: credential admin seenpro đang là giá trị mặc định của `os.getenv` → bỏ default, đổi mật khẩu.
- `docs/crawl-api-inventory.md`: chứa credential seenpro dạng plaintext, KHÔNG nằm trong `.gitignore` → xóa/redact trước khi commit.
- `backend.zip` (163 MB) chưa track — không commit.

**GATE trước khi commit (đủ 3 mới commit):**

1. Bộ test host firmware CHẠY thật và xanh — không chỉ avr-g++ syntax-check.
2. Xoá secret SeenPro khỏi code + `docs/crawl-api-inventory.md` và rotate mật khẩu (§10G).
3. KHÔNG commit file nào chứa secret.
- `.env.dev`: mật khẩu DB (đã gitignore).

## 9. Nguồn tham chiếu trong repo

- `docs/SEENGATE_SD/` — dump thẻ SD thật (dump con TEST "HETHONG.rar" chưa đưa vào repo).
- `docs/postman/` — API backend hiện có.
- `backend/src/main/java/vn/gasstation/integration/seenpro/` — adapter đọc seenpro.
- `rescue_seenpro.py` — crawler, liệt kê endpoint seenpro.

## 10. CHỐT các điểm còn mở (quyết định 2026-12-04)

- **A. HTTPS/TLS**: ATmega2560 + W5500 chỉ làm HTTP. Dev: POST plain HTTP tới backend local (`http://<ip-máy>:8080`). Production: relay HTTP luôn bật (VPS nhỏ / Cloudflare Worker / nginx|Caddy cổng 80) forward HTTPS về backend. KHÔNG dùng Render free cho ingest. Chọn relay sau.
- **B. Định danh trạm**: DEVICE.TXT dùng `stationCode` ngắn (vd ST01), KHÔNG dùng UUID. Bảng `device_credential(station_code PK, api_key_hash, station_ref, enabled)`; `station_ref` tùy chọn trỏ Station.id. Trạm chưa có trên SeenPro vẫn đăng ký được.
- **C. Thời gian**: board CÓ RTC nuôi pin cúc = **DS1307** (U9) — [Verified sơ đồ 2026-12-15, §13]. `finishedAt` lấy từ RTC; backend luôn tự đóng `received_at`.
- **D. DB**: Flyway migration `device_credential`, `device_transaction` (unique device_tx_id). Giao dịch thiết bị LƯU Postgres.
- **E. Format MABOM cũ**: không liên quan — firmware mới tự định nghĩa hàng đợi riêng.
- **F. upload4.php / synclog.php**: chưa cần (chỉ cho §7c).
- **G. Bảo mật (GẤP)**: xoá credential SeenPro khỏi `rescue_seenpro.py` + `docs/crawl-api-inventory.md`, rotate mật khẩu TRƯỚC khi push.
- **H. Vẫn [Unknown]** (chốt bằng capture §7d):
  - địa chỉ trụ 1 hay 2 ký tự; `trangThai` 1 ký tự hay mã 584/253; baud. (Bus đã chốt = Serial1, §13; còn chân DE/mức DE.)
  - lệnh 6/7 là tổng tích luỹ / tổng ca / số đếm; có reset không; độ phân giải; theo vòi hay gộp.
  - trụ có đọc lại giao dịch cũ theo mã không ("đồng bộ sổ" vs "poll nhanh + đối soát").
  - → Tất cả là hằng số trong khối PROTOCOL (`firmware/seengate/pump_protocol.h`); tầng protocol để STUB, build theo giả thuyết + simulator.

### Trạng thái triển khai (2026-12-04)

- **Backend ingest — XONG, đã test trọn vòng với Postgres local.** Module `vn/gasstation/ingest`, migration `V2__device_ingest.sql`.
  - `POST /api/v1/ingest/transaction` (permitAll trong SecurityConfig; xác thực `X-Station-Id` + `X-Api-Key` trong `IngestService`, key lưu SHA-256; thiếu header thì lấy stationId trong body).
  - **Nguyên tắc (V3): thiết bị đã xác thực KHÔNG BAO GIỜ nhận 400.** Body nhận dạng byte thô. UTF-8 hỏng được thay bằng U+FFFD. `DeviceTransactionNormalizer` sửa những gì sửa được: làm tròn số lẻ, số dạng chuỗi, suy ra giá hoặc lít, thêm tiền tố txid, băm txid quá dài, cắt chuỗi, giờ thiếu múi giờ. Mọi chỗ sửa được ghi vào `normalization_notes` kèm `raw_payload`. Thứ không cứu được (JSON hỏng, thiếu tiền, không có danh tính) thì lưu nguyên byte vào `device_ingest_quarantine` và vẫn trả 200 `status=QUARANTINED`. Nên 2xx = dữ liệu đã an toàn ở server.
  - Trùng txid → 200 `duplicate:true`; trùng txid mà khác nội dung → KHÔNG ghi đè, log `ingest.txid_conflict`.
  - `POST /api/v1/ingest/heartbeat` (firmware gửi mỗi 5 phút): lưu `firmware_version`, `device_queue_count`, `device_bad_count`, `last_seen_at`.
  - `POST /api/v1/devices` (Bearer) đăng ký/xoay key, trả key 1 lần + dòng `deviceTxtFormat`; `GET /api/v1/devices` kèm `alerts` (DEVICE_BADQ, SERVER_QUARANTINE, BACKLOG, OFFLINE, NEVER_SEEN); `GET /api/v1/devices/{code}/transactions` (map sang PumpCodeHistory); `GET /api/v1/devices/{code}/quarantine`.
  - `DeviceAlertMonitor` (@Scheduled, `app.ingest.alerts.interval` mặc định 15 phút) ghi WARN `event=device.alert`. Kênh cảnh báo hiện chỉ là log, chưa gửi Zalo/email.
  - Chưa làm: endpoint đánh dấu `resolved` cho quarantine (hiện phải UPDATE tay).
- **Gắn trạm + ghép lịch sử (V4, 2026-12-04).**
  - `device_credential.station_ref` = **Station.id** (UUID tất định `nameUUIDFromBytes("seenpro-station:"+tàiKhoản)`). Thêm `station_ref_code` (tài khoản SeenPro) và `station_ref_verified`.
  - `PUT /api/v1/devices/{code}/station {"stationRef": UUID | tài khoản SeenPro}` gắn trạm **không đổi apiKey**; rỗng = gỡ. Xoay key (`POST /devices`) không làm mất trạm đã gắn.
  - Quy đổi qua port `station.application.StationReferenceResolver`, cài đặt trong `integration.seenpro`. Tài khoản phân biệt hoa/thường vì UUID sinh từ chuỗi.
  - Thiết bị chưa gắn trạm vẫn ingest bình thường nhưng không hiện ở màn hình trạm nào; server cảnh báo `NO_STATION_REF`.
  - Màn hình lịch sử mã bơm: `PumpCodeHistoryService` ghép `PumpCodeHistoryProvider` (SeenPro) với `DevicePumpCodeHistorySource` (cài đặt `ingest/persistence/JdbcDevicePumpCodeHistorySource`) cho trạm đang chọn (`station.application.ActiveStationProvider` = trạm đã select trong phiên SeenPro).
    - Trạm không có dòng thiết bị khớp bộ lọc → gọi thẳng SeenPro, hành vi như cũ.
    - Có dòng thiết bị → trang p cần p+1 lần gọi SeenPro.
    - `PumpCodeHistory` có thêm trường `source` (`SEENPRO` | `DEVICE`).
  - Mốc thời gian thiết bị = `finished_at` nếu hợp lý, ngược lại `received_at`. Lọc ngày theo giờ Việt Nam.
  - Thiết bị không có khách hàng/hoá đơn: lọc khách hàng hoặc "Đã xuất" → không có dòng thiết bị. Bộ lọc tiền/lít chỉ hiểu `N`, `>=N`, `<N`...; cú pháp khác thì loại dòng thiết bị và ghi log.
  - Chưa xác nhận: SeenPro có hiểu tham số `sx` = `finishedAt,desc` không. Service tự sắp lại cửa sổ SeenPro trước khi ghép.
  - Chưa chống trùng giữa 2 nguồn (cùng một sale vừa ở SeenPro vừa ở thiết bị). Hiện không xảy ra vì trạm dùng firmware mới không đẩy lên SeenPro nữa; cần xử lý nếu làm §7c.
  - **Gắn trạm được kiểm chứng** với danh sách trạm SeenPro thật (`StationReferenceResolver.lookup` duyệt công ty → trạm qua CompanyService/StationService, có cache):
    - Khớp → `station_ref_verified=true`.
    - Không có trong danh sách → 422 `STATION_NOT_FOUND`.
    - Không đọc được danh sách (phiên SeenPro hết hạn, SeenPro lỗi) → 503 `STATION_SOURCE_UNAVAILABLE`.
    - Gửi `{"force":true}` thì vẫn gắn với `verified=false` và mang cảnh báo `STATION_REF_UNVERIFIED` cho tới khi PUT lại thành công. Cần cho trạm chưa có trên SeenPro (§10B).
    - Đăng ký kèm `stationRef` sai thì bị từ chối trước khi tạo key.
  - Frontend: màn hình lịch sử mã bơm hiện badge nguồn ("SeenPro" / "Thiết bị") cạnh số vòi.
  - **Hướng đi (chưa làm, không gấp):** trạm đã migrated thì snapshot lịch sử SeenPro vào DB thay vì đọc live mỗi lần. Thiết kế ở `docs/architecture.md`, mục "snapshot lịch sử SeenPro".
  - Integration test SQL trên Postgres thật: `GAS_IT_DB_URL=... GAS_IT_DB_USER=... GAS_IT_DB_PASSWORD=... mvn test -Dtest=JdbcDevicePumpCodeHistorySourceIT` (dùng schema riêng `it_device_history`, tạo rồi xoá).
  - Chưa làm: gắn device_transaction vào màn hình PumpCodeHistory hiện tại (đang đọc SeenPro); phân quyền admin cho `/api/v1/devices` (hiện mọi user đăng nhập đều gọi được).
- **Firmware 0.2.0 — hàng đợi `/Q` + `/BAD`.** Bị 4xx 3 lần thì chuyển sang `/BAD`: không xoá, thử lại mỗi 15 phút theo vòng xoay. Heartbeat mỗi 5 phút báo `queued`/`bad`. LED 3 chớp khi `/BAD` có hàng. Lệnh Serial `R` để thử lại. Header gửi kèm `X-Station-Id`. Kiểm tra gói tin bằng `firmware/tools/replay_ingest.sh` (gửi đúng từng byte như firmware).
- **Firmware — unit test logic (2026-12-04):** logic thuần tách ra `pump_protocol.*`, `fw_logic.*`, `clock_time.*`. Test ở `firmware/test/test_logic.cpp`, chạy bằng `bash firmware/test/run_tests.sh` (cần g++). **Chưa chạy được: máy chưa có g++** (bị chặn khi cài w64devkit). Mới chỉ kiểm cú pháp bằng avr-g++. Bug đã sửa: `derivePrice` tràn uint32 làm gửi giá sai lên server → giờ trả 0.
- **Firmware 0.3.0 + backend V5 — đối soát lớp 4 (2026-12-05).** Chi tiết ở `firmware/README.md`, mục "Đối soát đồng hồ tổng".
  - Stub lệnh 6/7 nằm trong `pump_protocol.h`: `PUMP_HAS_TOTALIZER 1`, `PUMP_HAS_COUNTER 0`, `TOTAL_DECIMALS 2`.
  - Mỗi trụ có một cửa sổ 15 phút:
    - Mở và đóng bằng một lần đọc đồng hồ tổng lúc trụ rảnh.
    - Trong cửa sổ cộng dồn lít các giao dịch đã chốt.
    - Lệch hoặc đồng hồ tụt thì ghi biên bản vào `/R` trên SD, rồi `POST /api/v1/ingest/reconciliation`.
  - Backend:
    - Bảng `device_reconciliation`, unique `(station_code, recon_id)`.
    - Cảnh báo `RECON_MISMATCH:n`.
    - Xem biên bản: `GET /api/v1/devices/{code}/reconciliation`.
    - Heartbeat gửi thêm `reconOk`, `reconMismatch`, `reconPending`.
  - Simulator có đồng hồ tổng và số đếm; `SIM_MISS_EVERY` tạo lần bơm "ẩn" để thử phát hiện lỡ.
  - Đã test trọn vòng trên Postgres local bằng `replay_ingest.sh RECON=1`: lưu được, trùng thì bỏ qua, JSON hỏng thì cách ly, sai key thì 401, cảnh báo hiện ra.
- **Firmware 0.4.0 + backend V6 — vá lớp 4 theo review (2026-12-05).** Trạng thái từng yêu cầu ở §7b:
  1. **Giữ dấu — XONG.**
     - Firmware: `MISSING` / `DOWNTIME_GAP` / `EXCESS` / `RESET` / `OK`.
     - Backend: cột `category` (MISSING, EXCESS, REVIEW, OK) với 3 cảnh báo riêng `RECON_MISSING`, `RECON_EXCESS`, `RECON_REVIEW`.
     - Bản 0.3.0 gửi `MISMATCH` được suy hướng theo dấu `diffMl`.
  2. **Bền qua reboot + mất điện — XONG.**
     - Cửa sổ nằm chung bản ghi `/SEQ/PxxA|B.TXT` với seq (định dạng mới gồm `gen` + cửa sổ; vẫn đọc được định dạng cũ).
     - Bản ghi được lưu mỗi lần chốt giao dịch và mỗi lần đóng cửa sổ.
     - Sau boot, cửa sổ còn mở được đóng ngay lần rảnh đầu tiên; thiếu lít thì ra `DOWNTIME_GAP`.
     - Lần đầu đời chỉ lấy mốc, không báo lệch giả.
     - Không dùng file `LASTTOT` riêng: lưu chung bản ghi để Σ cửa sổ và seq không bao giờ lệch nhau khi mất điện.
  3. **Khoá idempotent — XONG.** `reconId = <station>-<trụ>-W<windowIndex>`; `windowIndex` bền qua reboot, thẻ mới thì seed theo giây RTC.
  4. **Trụ bận liên tục — XONG.**
     - Quá hạn thêm `RECON_MAX_EXTENSION_MS` thì đóng cưỡng bức ngay sau một lần đọc giao dịch đang bơm.
     - Lượng đang bơm bị trừ khỏi mốc và tính cho cửa sổ sau; dung sai nới thêm `RECON_TOL_FORCED_ML`; cờ `forced`.
  5. **Tổng ca — CHƯA** (chờ capture). Nếu lệnh 6 là tổng ca thì mỗi ca sẽ sinh 1 `RESET` → `RECON_REVIEW`. Phải redesign trước go-live.
  6. **Snapshot khớp — XONG.** Cứ 4 cửa sổ khớp gửi 1 biên bản `OK`.
  7. **Biên bản hỏng — XONG.** Có cảnh báo `RECON_QUARANTINE:n`, tách khỏi `SERVER_QUARANTINE`.
  8. **Resolve — XONG.**
     - `POST /api/v1/devices/{code}/reconciliation/{id}/resolve` và `.../quarantine/{id}/resolve`, body `{"note"}`.
     - Ghi lại `resolved_at`, `resolved_by`, `resolved_note`.
  - Kiểm chứng:
    - Backend: 135 unit test pass; IT trên Postgres (`JdbcDeviceReconciliationStoreIT` + IT lịch sử): 7/7 pass.
    - Trọn vòng HTTP bằng `replay_ingest.sh RECON=1`: V6 áp lên DB dev, đúng category và cảnh báo.
    - Firmware: 54 test host — **CHƯA CHẠY** (không có g++), mới qua avr-g++ syntax-check.
  - Flash 53,5 KB, RAM 4.352/8.192 B. Buffer JSON tăng lên 448 B vì biên bản xấu nhất 411 B.
  - **Rủi ro phát hiện khi test (ĐÃ SỬA 2026-12-06, §12.9):**
    - POST ingest với `Content-Type: application/x-www-form-urlencoded` (curl mặc định; relay có thể đổi header) làm backend mất body → payload bị cách ly RỖNG, dữ liệu mất.
    - Firmware gửi `application/json` nên không dính. Cần chặn trước khi dùng relay.
- **Còn lệch so với §7b:**
  - Chưa có lớp 2–3: phát hiện lỡ theo số đếm từng vòng, `commitReconstructed`, cờ `reconstructed`. Chờ capture.
  - Chưa poll dày hơn cho trụ đang bơm (hiện round-robin đều).
  - txid hiện dùng seq cục bộ (`nextSeq`), chưa dùng số đếm của trụ.
  - Đang làm đúng: lưu SD trước, txid duy nhất, chốt active→done (= nhánh fallback của §7b), hằng số protocol nằm trong `pump_protocol.h`. Hàng đợi dùng `/Q/<số>.TXT` thay `/QUEUE/<txid>.json` vì SD Arduino chỉ hỗ trợ tên 8.3 (§11).
- **Firmware — BIÊN DỊCH OK, CHƯA CHẠY TRÊN PHẦN CỨNG.** `firmware/seengate/`, `firmware/pump_sim/`, hướng dẫn `firmware/README.md`. Build: `./firmware/build.sh dev|seengate|sim` (arduino-cli cục bộ trong `.tools/arduino-cli`). Flash ~53,5KB, RAM toàn cục 4,35/8KB (0.4.0).

## 12. Cập nhật 2026-12-06 (họp chú kỹ thuật + review firmware 0.4.0)

### 12.1. Phát hiện từ chú kỹ thuật — [Reported]

- **Double-miss có thật:** 2 lần bơm sát nhau thì lần trước mất.
- **Bản cũ chỉ đọc mã mới nhất, KHÔNG đọc lại mã cũ** → mất là mất luôn.
- **Bản cũ quét chậm** → cửa sổ lỡ rộng → nguyên nhân chính gây rớt mã.
- **19980 vs 20000 = đọc số CHƯA CHỐT**, không phải lỗi tốc độ. Quét nhanh không chữa được (có thể còn tệ hơn).
- **"Đang in" ≈ "đã truyền xong 1 mã bơm"** — mốc chốt giao dịch, không phải in giấy, theo chú hiểu [cần confirm].
  - ⚠️ Chuỗi `Dang in ...` trong source 2022 là UI in hoá đơn của MASTER (bấm nút) → red herring, KHÔNG phải tín hiệu chốt từ trụ.
- **1 con 2560 quét tối đa ~8 trụ** (ngưỡng chú khuyên). Trạm >8 trụ thì một master dễ không kham.
- **Thực nghiệm của chú:** tắt truyền mạng thì đỡ mất mã → xác nhận "gửi mạng chặn quét" là nguyên nhân gốc.

### 12.2. Yêu cầu firmware (mới / điều chỉnh)

- **Đọc-khi-SETTLED + đọc-kép xác nhận** cho MỌI giá trị đọc từ trụ (giao dịch, đồng hồ tổng). Chỉ nhận khi trụ đã rảnh và số đã đứng (2 lần đọc khớp nhau). Đây mới là cách chữa 19980/20000, KHÔNG phải quét nhanh.
- **Mốc chốt** = trạng thái "đã truyền xong 1 mã" (chú gọi "Đang in"); map vào `trangThai` — giá trị nào thì [cần confirm ở capture].
- **QUÉT KHÔNG BAO GIỜ ĐỢI MẠNG.** Phần lớn đã đạt (poller + uploader là state machine non-blocking). Còn 3 chỗ chặn:
  - DHCP chặn tới 6 s khi mất mạng (`DHCP_TIMEOUT_MS=6000`, lặp mỗi 30 s) → [Quyết định] production dùng **static IP**, dev dùng DHCP. Phương án dự phòng: DHCP-retry non-blocking.
  - `client.connect()` chặn tới `UPLOAD_CONNECT_TIMEOUT_MS=1500` khi không với tới backend → nice-to-have: connect non-blocking.
  - Ghi SD: giữ nhẹ, không chặn vòng quét.
- **Ngưỡng ~8 trụ/master.** Trạm >8 trụ → cân nhắc 2 master hoặc chip-2 (§12.6).

### 12.3. Mạng / deploy — [Quyết định] static IP cho production

- Mỗi trạm 1 IP tĩnh cho con SEENGATE (KHÔNG phải mỗi trụ — trụ nối RS485, không có IP).
- Cách lấy thông tin mạng, làm một lần mỗi trạm lúc lắp:
  1. Cho chạy DHCP một lần; firmware in `mang: x.x.x.x` + gateway/subnet/DNS ra Serial.
  2. Ghim thành tĩnh: chọn IP ngoài vùng DHCP của router, tránh trùng.
  3. Điền ip/gateway/subnet/dns vào config SD (`/HETHONG/NET.TXT`).
- Firmware đã có sẵn các trường này (`networkBegin`, `g_config.staticIp/ip/gateway/dns/subnet`).

### 12.4. Monitoring — [Quyết định] Telegram từ BACKEND

- KHÔNG gọi Telegram từ SEENGATE (AVR không làm HTTPS; không để token bot trên thiết bị).
- Luồng: `SEENGATE --HTTP--> Backend --HTTPS--> Telegram`. Backend đã có heartbeat (queued/bad/reconOk/reconMismatch/pumpsOnline/lastHttp...).
- Backend bắn Telegram khi:
  - trạm offline (lâu không heartbeat);
  - hàng đợi dồn;
  - lệch đối soát;
  - `/BAD` > 0;
  - `lastHttp` lỗi.
- Có lọc trùng + giới hạn tần suất.
- Firmware giữ Serial log (debug tại chỗ). Cân nhắc log SD xoay vòng (hộp đen) cho sự kiện quan trọng, ghi nhẹ để không chặn quét.

### 12.5. Bổ sung câu hỏi CAPTURE (§7d)

- Khi trụ đứng hẳn, master đọc KHỚP đúng hay lệch cố định? Sau "done" bao lâu số mới đứng?
- Mốc chốt ("Đang in") có ở MỌI lần bơm hay chỉ khi in hoá đơn? `trangThai` nào = đã chốt?
- Ở nhịp quét hợp lý, rớt 2 mã thực tế hiếm cỡ nào? (quyết có cần chip-2 không)
- Trạm lỗi thực tế mấy trụ? (so với ngưỡng ~8)
- (cũ) lệnh 6 tích luỹ hay tổng ca; lệnh 7 tiền hay số đếm; đọc theo mã được không; độ phân giải; theo vòi hay gộp.

### 12.6. Chip-2 (dự phòng) — [Inference]

- Ý chú: tách một chip chuyên quét (hoặc chip lo mạng) để poller không bị bận; 2560 chỉ lo mạng + LCD.
- Chỉ dựng nếu đo thấy một 2560 không kham (nhất là trạm >8 trụ).
- Lưu ý: RS485 chỉ có 1 master → chip mới phải LÀM master, feed 2560 qua cổng khác.
- Thêm chip không chữa 2 gốc (đọc chưa chốt + không đọc lại mã) → vẫn cần settled-read + lưới đồng hồ tổng.

### 12.7. Còn nợ / gate commit

- ~~Backend: lỗ Content-Type → mất body~~ — **XONG 2026-12-06** (xem §12.9).
- Gate commit:
  1. Test host firmware xanh:
     - ✅ [Verified 2026-12-07] trên máy dev bằng MSVC + ASan (VS Build Tools, `run_tests.sh` tự dùng khi không có g++):
       `test_logic` 64/64, `test_integration` 12/12 ở cả cấu hình mặc định và `PUMP_HAS_COUNTER=1`.
     - Bản g++ (ASan+UBSan) đã xanh 54/54 ở 0.4.0 [Reported — máy khác]. Nên chạy lại `bash firmware/test/run_tests.sh` trên máy có g++ một lần
       để có thêm UBSan và để chắc harness build sạch với g++ (chưa thử được ở đây).
  2. Xoá + rotate secret SeenPro (`rescue_seenpro.py`, `docs/crawl-api-inventory.md`) — 🔴 CHƯA xong, việc của người vận hành.

### 12.9. Đã làm theo §12 (2026-12-06) — firmware 0.5.0 + backend

- **Content-Type (backend).**
  - `ingest/api/IngestRawBodyFilter` (ưu tiên cao nhất, chỉ `POST /api/v1/ingest/*`) đọc body thô trước khi Spring/Tomcat kịp parse form.
  - Content-Type nào cũng nhận đúng từng byte: form-urlencoded, text/plain, không có header.
  - Content-Type lạ được ghi log `event=ingest.non_json_content_type`.
  - Đã test: `IngestApiTest` (body chứa `A+B & C=D` gửi dạng form tới nơi nguyên vẹn) và curl thật vào Tomcat → `STORED`, không bị cách ly.
- **Đọc-kép xác nhận (firmware, §12.2).**
  - `fw_logic`: `StableRead`/`stableFeed`/`txnKey`, `READ_CONFIRM_COUNT 2`, `READ_CONFIRM_MAX_TRIES 5`.
  - Poller có phase `ConfirmTxn`: lần "xong" đầu tiên phải đọc lại NGAY; chốt bằng số của lần đọc cuối khi đã khớp.
  - Đọc quá số lần mà số vẫn nhảy → không chốt, trả trạng thái cũ, vòng sau thử lại.
  - Trụ bơm lần mới khi đang xác nhận → vẫn chốt số đã thấy. Đếm vào `unsettled` (gửi trong heartbeat).
  - Đồng hồ tổng cũng đọc-kép trước khi đóng cửa sổ, trừ lúc đóng cưỡng bức.
  - Mốc chốt "Đang in" vẫn = `TXN_STATUS_DONE` [cần confirm].
  - Simulator có `SIM_UNSETTLED_READS` để thử: trả số hụt 20đ ngay sau "xong". Thời gian `thoiGian` giờ đứng yên khi đã xong.
- **Mạng (firmware).**
  - DHCP thành công → in IP/gateway/DNS/subnet kèm dòng mẫu `NET.TXT` để ghim IP tĩnh (§12.3).
  - DHCP thử lại dùng timeout 2,5 s (lần boot 6 s), giãn 30 s → 5 phút.
  - Vẫn là DHCP chặn → production BẮT BUỘC IP tĩnh. `client.connect` non-blocking: CHƯA làm (nice-to-have).
- **Telegram (backend, §12.4).**
  - `ingest/application/AlertDigest`: lọc trùng + giới hạn tần suất, mỗi chu kỳ `DeviceAlertMonitor` (15 phút) gửi TỐI ĐA 1 tin gộp.
  - Báo khi: loại cảnh báo mới, số đếm tăng, nhắc lại sau `ALERTS_TELEGRAM_REMIND` (6h), hoặc hết cảnh báo.
  - Gửi lỗi → không đánh dấu đã gửi, chu kỳ sau báo lại. Trạng thái nằm trong RAM: restart thì báo lại một lần.
  - `ingest/notify/TelegramAlertChannel`: Bot API `sendMessage`. Token không bao giờ vào log.
  - Bật bằng env `ALERTS_TELEGRAM_ENABLED=true`, `TELEGRAM_BOT_TOKEN`, `TELEGRAM_CHAT_ID` (xem `.env.example`). Mặc định TẮT.
  - Cảnh báo mới `LAST_HTTP:<mã>`: `lastHttp` trong heartbeat ≥ 300. 0 = mất kết nối thoáng qua, không báo (đã có OFFLINE/BACKLOG).
  - Loại gửi Telegram mặc định: OFFLINE, BACKLOG, DEVICE_BADQ, LAST_HTTP, RECON_MISSING/EXCESS/REVIEW/QUARANTINE, SERVER_QUARANTINE.
  - Chưa thử với bot Telegram thật (cần token của người vận hành). Đã test bằng HTTP server giả.
- **Kiểm chứng:**
  - Backend: 152 unit test pass + 7 IT Postgres pass.
  - Firmware: build dev 55.250 B flash / 4.368 B RAM, SEENGATE 55.012 B, sim 8.018 B, 0 warning.
  - Biến thể `PUMP_HAS_COUNTER=1` và `READ_CONFIRM_COUNT=1` cũng build được.
  - Host test: CHƯA CHẠY (xem gate §12.7).
- **Chưa làm:** log SD xoay vòng (hộp đen), connect non-blocking, poll dày hơn cho trụ đang bơm.

### 12.10. Test tích hợp state machine trên host (2026-12-07)

- Gồm `firmware/test/test_integration.cpp` và fake phần cứng ở `firmware/test/host/`; cách dùng và giới hạn ở `firmware/README.md`.
- 12 kịch bản:
  - bơm thường (lưu SD trước rồi mới gửi);
  - idempotent: mất phản hồi, gửi lại cùng txid;
  - mất điện trước khi lưu seq → reboot → chốt lại cùng txid;
  - lỡ giao dịch giữa 2 lần poll → MISSING đúng lượng lỡ, có `counterDelta` ở bản có số đếm;
  - reboot giữa cửa sổ → `DOWNTIME_GAP`;
  - lần đầu đời chỉ lấy mốc;
  - bản ghi rách bị bỏ và lấy mốc lại; bản ghi mới nhất rách thì quay về bản cũ;
  - mất mạng: quét vẫn chạy, chỉ chặn ≤ 1 lần connect; mạng lại thì gửi hết, không trùng;
  - đóng cưỡng bức;
  - số chưa chốt (§12.2);
  - trụ chết không chặn trụ khác.
- Lớp 2–3 (`commitReconstructed`, cờ `reconstructed`) vẫn CHƯA có. Test "double-miss" khẳng định cái đang có: lỡ = biên bản MISSING, không mất im lặng.
- **Bug harness tìm ra, đã sửa:**
  1. Đóng cưỡng bức với trụ bơm chậm: lít đang bơm làm tròn lên, đồng hồ tổng cắt → mốc đóng hụt dưới mốc mở 1 đơn vị.
     Hậu quả là **RESET giả → cảnh báo RECON_REVIEW giả**. Sửa: `forcedCloseTotal()` kẹp về mốc đầu nếu hụt trong dung sai đóng cưỡng bức.
  2. `rtc::parse` (lệnh Serial `T`) cắt số trước khi kiểm: `2026-257-04` thành tháng 1. Sửa: từ chối trường > 99.
- Firmware sau sửa: dev 55.412 B flash / 4.368 B RAM, không warning.

### 12.8. Thuật ngữ

1 trạm = 1 cây xăng = 1 SEENGATE + 1 router + 1 IP. Trụ bơm nối RS485, không có IP. Trạm >8 trụ có thể cần 2 master = 2 IP.

## 13. Cập nhật 2026-12-15 (sơ đồ Mach_Master_12_7_2026.pdf + chốt với chú)

### 13.1. Phần cứng — chốt từ sơ đồ
- MCU gắn ATmega2560 (signature 0x1E9801). Sơ đồ vẽ symbol "ATMEGA1280" (cùng pinout 100 chân), chỉ là symbol.
- Thạch anh 14.7456 MHz [khách chốt]. Sơ đồ ghi "Z1 16M" là nhãn mặc định chưa sửa → GIỮ `F_CPU=14745600`.
- RTC = **DS1307** (U9, I2C, pin cúc 3V, thạch anh 32.768k Z3). Hết treo DS1307 vs DS1302.
- W5500 (U15) dùng chung bus SPI với SD.

### 13.2. Bản đồ UART

| UART | Chân chip | Đi đâu |
|---|---|---|
| UART0 | PE0/PE1 | USB/debug + header P7 |
| **UART1** | PD2/PD3 (chân 45/46) | **BUS TRỤ BƠM** — opto 6N137 (U11/U12) → MAX485 U13 |
| UART2 | PH0/PH1 (chân 12/13) | RẢNH — RX_2 ra header P9 (chỗ cắm ESP32 nếu cần) |
| UART3 | PJ0/PJ1 (chân 63/64) | RS485 bus #2 — 6N137 (U7/U10) → MAX485 U4, KHÔNG nối trụ |

### 13.3. RS485 — chốt
- **Mọi trụ trên MỘT bus = UART1 (Serial1)** [chú xác nhận 2026-12-15]. Firmware chỉ quét Serial1. Giả thuyết chia trụ ra 2 bus đã loại. Ghi chú cũ "Serial2/Serial3" là đoán sai.
- Cả 2 bus cách ly opto: 6N137 cho TX/RX, TLP521 cho DE, cộng MAX485. Mỗi bus GND riêng (GND2/GND3) → lưu ý khi sniff/tap (§7d): đấu GND theo GND2 của bus trụ.
- Bus #2 (UART3): mục đích chưa rõ, không gấp, firmware bỏ qua.
- **DE/RE bus trụ = D38 (PD7)** — [Verified netlist 2026-12-15], xác nhận lại ở flash-test.
  - Net Enable_1 → Q4 (TLP521) → DE/RE của MAX485 U13 (transceiver bus trụ). Enable_1 nối PAD 50 = PD7 = Arduino D38.
  - Sơ đồ ghi nhãn "PD6" ở pad 50 là label lệch (pad 50 và 70 bị ghi sai, các pad 45/47/48/51/52 khớp datasheet) → tin SỐ PAD.
  - Lý luận cũ "Enable_70 = PG2 = D39" là SAI, đã bỏ.
  - Dự phòng: nếu bench cho thấy chân thật là PD6 (không có số Arduino) → `-DPUMP_DE_PORTD_BIT=6`.
  - Opto có thể ĐẢO mức DE → chốt ở flash-test (`PUMP_DE_TX_LEVEL`).

### 13.4. Hệ quả thiết kế
- Mọi trụ (tới 12, MAXSLAVE 16) dồn 1 bus + 1 con 2560 → vượt ngưỡng ~8 trụ (§12.1) → củng cố nguyên nhân rớt mã. Hướng non-blocking + quét nhanh + lưới đồng hồ tổng nhắm đúng chỗ này.
- Ước lượng [Inference, theo giao thức giả thuyết]: 1 lần đọc giao dịch ở 9600 baud ≈ 5 ms gửi + ≈ 33 ms trả + 5 ms nghỉ ≈ 45 ms. 12 trụ ≈ 0,55 s/vòng (> `POLL_ROUND_MS` 300), mỗi trụ chết thêm 150 ms timeout. Đo thật ở capture.
- Chip-2 (nếu cần) là để offload, KHÔNG phải để chia trụ. UART2 rảnh (P9) là chỗ cắm ESP32.

### 13.5. Header (tiện khi nạp/đấu)
- P8 (ISP, 1x10): 1=Reset, 3=MISO(SD_DO), 4=VCC, 5=3V3, 6=GND, 7=MOSI(SD_DI), 9=SCK(SD_SCK), 8=TX_3V, 10=RX_3V.
- P7: 1=VCC, 2=RX_0, 3=TX_0, 5=Reset → UART0/debug.
- P9 (LAN): SPI W5500 + RX_2 + VCC/GND. P3 (PRINTER): UART máy in. P1 POWER_IN 12V, P2 POWER_MAY, P4 ANTENNA.

### 13.6. Đã làm trong firmware (2026-12-15)
- `board.h`:
  - `PUMP_BUS` mặc định **1** → `PUMP_SERIAL = Serial1` (RX1 D19, TX1 D18).
  - `PIN_RS485_DE` mặc định **38** (sửa 2026-12-15 theo netlist; trước đó để nhầm 39), ghi đè được bằng `-DPIN_RS485_DE=`.
  - Dự phòng `-DPUMP_DE_PORTD_BIT=n` lái thẳng PORTD (sbi/cbi nguyên tử, không đụng RX1/TX1).
  - Mới `PUMP_DE_TX_LEVEL` (HIGH; `-DPUMP_DE_TX_LEVEL=LOW` nếu opto đảo).
  - `PUMP_BUS=2|3` chỉ còn để thử trên board khác.
- Boot log in `bus=Serial1 DE=D38 phat=HIGH` để đối chiếu lúc flash-test.
- Portability (sau khi verify g++/ASan/UBSan trên Linux):
  - `.gitattributes`: `*.sh text eol=lf`.
  - `strlcpy` trong fake Arduino.h được guard theo glibc ≥ 2.38 và macOS/BSD (dùng `#if` lồng).
  - Đã kiểm 4 trường hợp bằng preprocessor GCC.
- Test host:
  - Bus giả giờ tôn trọng chiều DE: byte phát lúc DE ở chiều nghe bị rơi; trụ trả lời chỉ tới khi DE đã về chiều nghe.
  - Cấu hình counter chạy với DE đảo (`LOW`).
  - Đã thử cố ý làm hỏng DE → test đỏ đúng.
- Kết quả: `test_logic` 64/64, `test_integration` 12/12 × 2 cấu hình.
- Build AVR không warning: dev 55.448 B / 4.372 B RAM, SEENGATE 55.210 B.
- Còn mở: xác nhận DE=D38 + mức DE ở flash-test; baud thật (capture). Bus #2 (UART3): firmware bỏ qua.

## 11. Ghi chú kiểm chứng (đối chiếu code/tài liệu, 2026-12-04)

**Backend**
- Postgres: V1 (user/role/audit) + V2 (device_credential/device_transaction). Station/Company vẫn KHÔNG có bảng — đọc live từ SeenPro.
- `Station.id` hiện là UUID `nameUUIDFromBytes("seenpro-station:"+account)` (`SeenProStationMapper`), không phải dạng `ST01`. Chưa chốt stationId trên SD là UUID hay mã ngắn.
- `SecurityConfig` bắt Bearer cho mọi request → ingest cần filter `X-Api-Key` riêng, không đi CORS.
- Build: xem memory build-toolchain (JDK 25 + Maven local trong `.tools/`).

**Chân ATmega2560: số trong handoff gốc là số chân vật lý TQFP-100, KHÔNG phải số Arduino**

| Chức năng | Port | Chân vật lý | Arduino Mega |
|---|---|---|---|
| CS W5500 | PB0 | 19 | D53 |
| SCK | PB1 | 20 | D52 |
| MOSI | PB2 | 21 | D51 |
| MISO | PB3 | 22 | D50 |
| SD CS | PL0 | 35 | D49 |
| **Serial1 RX / TX — BUS TRỤ** (§13) | PD2 / PD3 | 45 / 46 | D19 / D18 |
| **DE/RE bus trụ** (net Enable_1 → Q4 → U13, netlist §13.3) | PD7 | 50 | D38 |
| Serial2 RX / TX (rảnh, header P9) | PH0 / PH1 | 12 / 13 | D17 / D16 |
| DE/RE bus Serial2 | PD7 | 50 | D38 |
| Serial3 RX / TX (RS485 bus #2, không nối trụ) | PJ0 / PJ1 | 63 / 64 | D15 / D14 |
| ~~DE/RE bus Serial3 = PG2/D39~~ — chưa kiểm; firmware không dùng bus #2 | | | |

→ SPI của SEENGATE TRÙNG SPI chuẩn Mega (D50–D53). DE bus trụ nằm ở **PAD 50 = PD7 = D38**, KHÔNG phải Arduino D50 (= MISO): `pinMode(50,...)` sẽ phá SPI/SD/W5500.

**Rủi ro firmware cần xử lý trong thiết kế**
- Thư viện SD Arduino chỉ hỗ trợ tên 8.3 → `/QUEUE/<txid>.json` không chạy. Dùng tên số (vd `/Q/00000123.TXT`) + con trỏ head/tail trên SD; txid nằm trong nội dung file. Thứ tự duyệt thư mục FAT không đảm bảo "cũ nhất trước".
- Core Arduino Mega mặc định `F_CPU=16000000` → cần board definition riêng (`boards.local.txt` hoặc PlatformIO `board_build.f_cpu = 14745600L`).
- Backend trên Render chỉ HTTPS; ATmega2560 + W5500 không làm TLS thực tế → cần endpoint HTTP (relay/proxy) hoặc server khác; apiKey sẽ đi plaintext. Render free cold start ~1 phút > timeout 2–3s (queue chịu được, nhưng sẽ retry nhiều).
- Nếu SD bị thay/format, `/SEQ` reset → txid lặp → backend coi là trùng, trả 200 và BỎ data mới. Cần chống: thêm boot/epoch id vào txid hoặc backend trả lỗi khi trùng txid mà payload khác.
- `trangThai` là 1 ký tự trong khung nhưng giá trị báo cáo (584/253) là 3 chữ số → mâu thuẫn, cần capture.
- Định dạng `addr` (1 ký tự hay 2 số "01"? trụ ≥10?) chưa rõ.
- `finishedAt` lấy từ RTC của MASTER (§10C, đã làm driver DS1307); thoiGian[12] từ trụ / lệnh `a` là nguồn dự phòng chưa dùng.
- Timeout 1s/trụ × 16 trụ chết = 16s chặn vòng → dùng state machine non-blocking, timeout ngắn (~150ms).
- Pseudocode `Serial2.print("<" + addr + "3>")` là cộng con trỏ trong C++ (bug) → dùng buffer char + snprintf.
