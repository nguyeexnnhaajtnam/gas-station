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

## 4. Giao thức đọc trụ qua RS485 — ⚠️ ĐÃ THAY THẾ bằng capture thật, xem §14

Mục này là GIẢ THUYẾT GỐC (nguồn: SEENPRO-...zip cũ, Slave_ESP/*.ino — code slave↔cò bơm đi WiFi của kiến trúc
2022, zip KHÔNG có trong repo) — giữ lại để đối chiếu lịch sử, KHÔNG dùng để code nữa. Capture bus RS485 thật
2026-12-19 (§14) cho thấy khung THẬT khác hẳn bảng dưới (baud 115200 không phải 9600, lệnh 3 không có
dauCham/thoiGian, lệnh 7 mới là đồng hồ tổng chứ không phải lệnh 6, mọi câu hỏi có hậu tố `S<digit>`...).

| Mã | Chức năng | Gửi | Trả về |
|---|---|---|---|
| 3 | Đọc giao dịch | `<addr 3>` | `< tien[8] lit[8] dauCham[1] trangThai[1] thoiGian[12] >` |
| 4 | Đọc giá | `<addr 4>` | `< gia[5] >` (ký tự 2–6) |
| 6 | Đọc tổng lít | `<addr 6>` | 9 ký tự, vị trí 2–10 |
| 7 | Đọc tổng ca | `<addr 7>` | 9 ký tự |
| 2 | Ghi giá | `<addr 2 [giá]>` | chứa `OK2` |
| 8 | Ghi tổng ca | `<addr 8 [data]>` | báo nhận |
| a | Đọc thời gian | `<addr a>` | 6 ký tự |

[Unknown] còn treo từ bảng này (chưa capture tới): lệnh 2/8/9 (ghi giá/tổng ca/giờ) và lệnh `a` (đọc giờ) — §14
chỉ nghe được chiều ĐỌC bình thường, không thử lệnh ghi. Lệnh 6 thật sự làm gì vẫn [Unknown] hoàn toàn (§14 mục 5).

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
- **H. Đã chốt bằng capture §14 (2026-12-19):** địa chỉ 1 ký tự (không đệm 0); baud 115200; `trangThai` 2 ký tự
  (không phải mã 3 chữ số 584/253 — điều đó có thể là mã khác, không phải trường này); lệnh 7 = tổng lít (mL),
  KHÔNG phải lệnh 6; bus/DE đã chốt từ flash-test §13. Tất cả đã vào `firmware/seengate/pump_protocol.h` làm
  hằng số [Verified], không còn STUB.
  **Vẫn [Unknown]** (xem §14 mục 7 để đủ danh sách):
  - địa chỉ trụ ≥ 10 (trạm > 9 trụ) đánh địa chỉ thế nào.
  - lệnh 6 là gì; lệnh 7 có reset không (tổng ca?); theo vòi hay gộp cả trụ.
  - trụ có đọc lại giao dịch cũ theo mã không ("đồng bộ sổ" vs "poll nhanh + đối soát") — vẫn CHƯA capture được.
  - ý nghĩa đầy đủ của hậu tố `S<digit>` ở lệnh 4/7 (lệnh 3 đã suy ra khá chắc, xem §14 mục 6).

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

### 12.5. Bổ sung câu hỏi CAPTURE (§7d) — phần lớn đã trả lời ở §14 (2026-12-19)

- ~~Khi trụ đứng hẳn, master đọc KHỚP đúng hay lệch cố định? Sau "done" bao lâu số mới đứng?~~ — [Verified §14
  mục 3]: đứng hẳn ở status[1]='2' (vừa xong), số ĐÚNG ngay (ví dụ 5e không thấy lệch kiểu 19980/20000 lúc "2";
  lệch chỉ thấy lúc status[1]='8' đang bơm, là chuyện khác — đang bơm thì số còn tăng, không phải chưa chốt).
- ~~Mốc chốt ("Đang in") có ở MỌI lần bơm hay chỉ khi in hoá đơn? `trangThai` nào = đã chốt?~~ — [Verified §14
  mục 3]: `trangThai` = 2 ký tự, chốt khi status[1] CHUYỂN sang '2'. "Đang in" của chú có thể là mô tả cảm tính,
  KHÔNG phải một giá trị `trangThai` riêng — chưa thấy mã nào khác '2' đóng vai trò "chốt".
- Ở nhịp quét hợp lý, rớt 2 mã thực tế hiếm cỡ nào? (quyết có cần chip-2 không) — CHƯA đo được (vali demo không
  đại diện tải thật 8+ trụ).
- Trạm lỗi thực tế mấy trụ? — CHƯA đo.
- ~~(cũ) lệnh 6 tích luỹ hay tổng ca; lệnh 7 tiền hay số đếm~~ — [Verified §14 mục 5]: lệnh 7 = đồng hồ tổng lít
  (mL), KHÔNG phải số đếm; lệnh 6 vẫn hoàn toàn [Unknown] (chưa thấy trong log). Còn mở: lệnh 7 có reset theo ca
  không; theo vòi hay gộp cả trụ (trụ capture chỉ có 1 vòi/trụ nên chưa phân biệt được).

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
- ~~`trangThai` là 1 ký tự trong khung nhưng giá trị báo cáo (584/253) là 3 chữ số → mâu thuẫn, cần capture.~~ —
  [Verified §14]: `trangThai` thật là 2 ký tự; 584/253 không khớp với bất kỳ cặp nào thấy trong log, có thể là mã
  một hệ thống khác (POS/hoá đơn) chứ không phải trường này.
- ~~Định dạng `addr` (1 ký tự hay 2 số "01"? trụ ≥10?) chưa rõ.~~ — [Verified §14]: 1 ký tự cho trụ 1-9. Trụ ≥10
  vẫn [Unknown].
- `finishedAt` lấy từ RTC của MASTER (§10C, đã làm driver DS1307); thoiGian[12] từ trụ / lệnh `a` là nguồn dự phòng
  chưa dùng. [Verified §14]: khung lệnh 3 thật KHÔNG có trường giờ (`thoiGian` không tồn tại) — `finishedAt` CHỈ
  còn nguồn RTC của MASTER; lệnh `a` (đọc giờ trụ) chưa thấy trong log, vẫn không dùng được.
- Timeout 1s/trụ × 16 trụ chết = 16s chặn vòng → dùng state machine non-blocking, timeout ngắn (~150ms).
- Pseudocode `Serial2.print("<" + addr + "3>")` là cộng con trỏ trong C++ (bug) → dùng buffer char + snprintf.

## 14. Giao thức master ↔ trụ — kết quả bắt gói thật (2026-12-19)

Nguồn: nghe lén bus RS485 trong vali demo (master gốc SEENGATE + 1 bo trụ thật + encoder), USB–RS485 kẹp song
song (nghe thụ động), Serial Monitor 115200. `[Verified]` = thấy trực tiếp trong log, đối chiếu được với màn
hình trụ · `[Inference]` = suy luận, cần chú xác nhận / bắt thêm. **Thay thế toàn bộ §4 cũ** — §4 giờ chỉ giữ
để đối chiếu lịch sử.

### 14.1. Lớp vật lý — [Verified]

115200 baud, 8N1 (không phải 9600). Khung `< … >` ASCII, không có checksum trong bất kỳ khung nào.

### 14.2. Câu hỏi của master — [Verified] khung, [Inference] ý nghĩa S\<n>

Dạng `< địa chỉ[1] lệnh[1] S digit[1] >`, ví dụ `<13S0>` = trụ 1, lệnh 3, S0. Địa chỉ 1 chữ số (không đệm 0).
Master quét vòng 2→3→…→8→1 liên tục; trụ không tồn tại thì im lặng.

MỌI câu hỏi đều có hậu tố `S<digit>` — kể cả lệnh 4/lệnh 7, không chỉ lệnh 3. Với lệnh 3: S0 = hỏi thường; khi
trụ vừa báo trạng thái đặc biệt (status[1] = 2/7/9) thì lần hỏi KẾ TIẾP master lặp lại đúng chữ số đó
(`x7→<n3S7>`, `x2→<n3S2>`, `x9→<n3S9>`) như một cái "ack", rồi trụ mới chuyển tiếp/xoá cờ — thấy nhất quán ở
nhiều đoạn log độc lập (đổi giá §14.6, nhấc vòi/xong §14.8). Với lệnh 4/lệnh 7 lúc khởi động thấy S1/S2 — CHƯA
rõ đây là ack tương tự hay chỉ là quy ước bookkeeping riêng của master gốc (§14.10 mục còn mở). Firmware mới
(`ackDigitFor()` trong `pump_protocol.cpp`) chỉ làm theo phần ĐÃ CHẮC: ack cho lệnh 3 theo status[1] gần nhất,
còn lệnh 4/7 luôn gửi S0.

### 14.3. Lệnh 3 — đọc màn hình / giao dịch hiện tại — [Verified]

Trả lời: `< addr[1] TIỀN[8] LÍT[8] TRẠNG_THÁI[2] >` → 19 ký tự trong ngoặc.

- Tiền/lít: **8 ký tự, hàng đơn vị đứng TRƯỚC** (little-endian theo vị trí thập phân); `:` = vị trí không có chữ
  số (không phải chữ số 0) — toàn bộ 8 ký tự `:` khi giá trị = 0 ("màn hình vừa xoá về 0").
- Lít CỐ ĐỊNH 2 chữ số thập phân (không còn `dauCham` thay đổi được như giả thuyết cũ).
- Đối chiếu màn hình (4 ví dụ, xem log gốc): `<15613161:8976::::20>` → 1.613.165đ / 67,98L; `<1331826::7462::::12>`
  → 628.133đ / 26,47L (= 23.730đ/L); `<1000212::398:::::10>` → 212.000đ / 8,93L; `<10003586:60731:::22>` →
  6.853.000đ / 137,06L (lít 5 chữ số vẫn gọn trong ô 8 ký tự).
- `TRẠNG_THÁI` 2 chữ số: chữ số THỨ HAI (status[1]) là mã thật — `0` nghỉ · `8` đang bơm · `2` vừa xong (CHỐT ở
  đây, tiền/lít vẫn là số giao dịch vừa hoàn tất) · `7` nhấc vòi/xin bơm [Inference] · `9` vừa đổi giá. Chữ số
  ĐẦU (status[0]) — **CHƯA RÕ** [Unknown]; giả thuyết "cờ lật 1↔2 mỗi giao dịch" đã bị BÁC BỎ (2 lần bơm liền
  không lật: 10→18→12 rồi lại 10→18→12).
- `;` thay cho cả 2 ô tiền/lít = giao dịch vừa hiển thị bị XOÁ vì giao dịch mới bắt đầu trước khi master kịp xác
  nhận (thấy khi bơm 2 lần liền tay, §14.9) — KHÔNG phải lỗi khung, là trạng thái hợp lệ nhưng "không có số".
- ⚠️ Giá có thể hiển thị sai đơn vị trên app hiện tại ("28 ₫" thay vì "25.650 ₫") — nghi backend/FE đang thiếu
  hệ số đâu đó NGOÀI khung RS485 này; chưa xác nhận, không tự ý nhân hệ số ở tầng firmware.

### 14.4. Lệnh 4 — giá — [Verified]

`<addr 4 S n>` → `< addr[1] giá[5] S<digit> >`, thứ tự BÌNH THƯỜNG (không đảo), không có `:`. Vd `<123730S0>` =
trụ 1, giá 23.730đ — khớp màn hình.

### 14.5. Lệnh 7 — đồng hồ tổng lít — [Verified], thay thế hoàn toàn giả thuyết "lệnh 6"

`<addr 7 S n>` → `< addr[1] tổng[9] S<digit> >`. 9 chữ số, thứ tự bình thường, **đơn vị mL** (không phải 0,01L
như giả thuyết cũ): `158300000` = 158.300,000 L. Tăng đúng bằng số lít mỗi lần bơm (đối chiếu 3 lần bơm liên
tiếp, lệch tối đa 16 mL do màn hình lệnh 3 làm tròn 0,01L còn đồng hồ tổng chính xác tới mL) — đây là "oracle"
cho đối soát lớp 4 (CLAUDE.md §7b), độ phân giải 1 mL.

**Lệnh 6 chưa thấy trong log** — hoàn toàn [Unknown], không dùng.

### 14.6. Luồng đổi giá — [Verified] trình tự, [Inference] ý nghĩa S9

`<13S0>` → trụ báo status "…19" (status[1]='9') → master `<14S0>` đọc giá mới → trụ trả giá kèm `S9` → master
`<13S9>` (ack) → trụ về "…10" (status[1]='0'). Lúc status[1]='8' (đang bơm), tiền và lít có thể lệch 0,1–0,3%
so với tiền=lít×giá — đây chính là hiện tượng "đọc số CHƯA CHỐT" (19980/20000) đã biết từ §12.1, KHÔNG phải lỗi
tốc độ quét; lúc status[1]='2' thì luôn khớp chính xác.

### 14.7. Thời gian quét của master gốc — [Verified, mốc giờ chính xác tới ms]

Trụ trả lời sau 16,5–19,6 ms kể từ đầu câu hỏi. Master gốc gửi câu kế tiếp 45–50 ms sau khi nhận trả lời. Địa
chỉ không có trụ: master chờ hết timeout ~332–335 ms (có lúc ~400 ms khi bận việc khác). 1 vòng 8 địa chỉ mất
2,40–2,47 s → mỗi trụ thật chỉ được hỏi ~mỗi 2,45 s — **đây là cơ chế chính gây mất mã** (trong khoảng 2,45s đó
nếu có ≥2 lần bơm sát nhau thì lỡ chắc).

→ Hệ quả thiết kế: `PUMP_RESPONSE_TIMEOUT_MS` 150ms hiện tại đã rộng rãi (~10x so với 16,5–19,6 ms thật, an
toàn); `POLL_ROUND_MS` 300ms + chỉ hỏi trụ có cấu hình (không hỏi tràn lan như master gốc) → một vòng quét của
firmware MỚI chỉ mất vài chục ms, nhanh hơn RẤT nhiều so với 2,45s của master gốc — đây là ưu điểm thiết kế có
sẵn, không cần sửa thêm vì lý do này.

### 14.8. Bơm liền tay — tái hiện lỗi mất mã & bằng chứng đối soát cứu được — [Verified]

Hai lần capture độc lập (bơm 2–3 lần liên tiếp không nghỉ) đều cho thấy: số CUỐI của lần bơm trước có thể bị
thay bằng `;` trước khi master kịp đọc (khung vẫn mang status[1] cũ thêm 1-2 lần đọc rồi mới đổi). Trong cả 2
lần, **đồng hồ tổng (lệnh 7) vẫn tăng đúng tổng số lít thật** — chênh giữa 2 lần đọc đồng hồ tổng = đúng tổng
các lần bơm (kể cả lần bị mất số), trừ các lần ĐÃ chốt được ra thì ra đúng số của lần bị lỡ (sai số ≤ 1 mL do
làm tròn màn hình). → Bằng chứng trực tiếp cho thiết kế đối soát lớp 4 (CLAUDE.md §7b): lệnh 3 có thể lỡ số
cuối, nhưng lệnh 7 luôn đối chiếu ra đúng phần bị lỡ trong vòng 1 cửa sổ (≤15 phút) — KHÔNG mất tiền âm thầm,
chỉ chậm hơn so với việc tái dựng giao dịch ngay lập tức (lớp 2-3, chưa làm — xem §7b mục "Lớp 2-3 CHƯA CÓ").

### 14.9. Khởi động master gốc — [Verified trình tự], [Inference mạnh] ý nghĩa

- Khởi động mất ~1 phút trước gói đầu tiên — giả thuyết mạnh: `Ethernet.begin(mac)` chờ DHCP, thư viện timeout
  mặc định 60s, vali demo không cắm mạng. Firmware MỚI đã tránh được: quét trụ KHÔNG đợi mạng (§12.2), mạng chạy
  nền; production dùng IP tĩnh (§12.3) nên không có pha chờ DHCP này.
- Trình tự quan sát: `<n7S1>` cho mọi n (đọc totalizer, S1) → `<14S2>` (đọc giá, S2) → `<13S9>` (đọc giao dịch,
  S9) rồi mới vào vòng quét thường (S0). **Totalizer bị cắt khi mất điện: tròn về lít chẵn** (vd `...2062` trước
  khi rút điện → `...2000` sau khi cắm lại) — bo trụ có vẻ chỉ lưu totalizer theo lít chẵn khi mất điện
  [Inference mạnh]. → Đối soát phải chấp nhận totalizer tụt < 1 L sau khi trụ mất điện là BÌNH THƯỜNG, không
  báo động sai (logic `forcedCloseTotal`/dung sai `RECON_TOL_*` hiện tại đã đủ rộng cho việc này, không cần sửa
  thêm riêng cho trường hợp khởi động).
- Firmware MỚI **không** bắt chước chuỗi khởi động S1→S2→S9 này: với cơ chế ack-theo-status chung (§14.2), lần
  đọc cmd3 ĐẦU TIÊN sau boot sẽ thấy status cũ còn sót (nếu có) và tự động hội tụ về đúng ack ở lần đọc kế tiếp
  — chỉ chậm hơn đúng 1 vòng quét so với master gốc, không cần state đặc biệt cho lúc khởi động.

### 14.10. Hệ quả cho firmware — ĐÃ ÁP DỤNG (2026-12-19, firmware 0.6.0)

- `PUMP_BAUD=115200`, `PUMP_ADDR_WIDTH=1`; mọi câu hỏi có hậu tố `S<digit>` (`PumpBus::request` 3 tham số).
- `pump_protocol.cpp` viết lại `parseTxn`: `addr[1]+tien[8]+lit[8]+trangThai[2]`, đảo chữ số kiểu
  little-endian, `:` = trống, lít cố định 2 số lẻ. `decode8()` từ chối mọi ký tự khác `0-9`/`:` (kể cả `;`) —
  coi là khung không có số hợp lệ, không suy ra số từ khung đó (đúng theo "kiểm định dạng chặt").
  `PumpBus::payload()` bỏ đúng số ký tự địa chỉ VỪA GỬI (không phải hằng số cố định) — an toàn cho cả addr ≥ 10
  dù cách đánh địa chỉ đó vẫn [Unknown].
- Chốt giao dịch theo `status[1]`: `'2'` = CHỐT (giữ nguyên luật đọc-kép xác nhận §12.2 không đổi), còn lại =
  active. fp (fingerprint chống chốt trùng sau reboot) CHỈ còn dựa trên tiền+lít — khung thật không có giờ để
  trộn vào như giả thuyết cũ, không còn phân biệt được 2 lần đọc CÙNG tiền+lít ở 2 THỜI ĐIỂM khác nhau trong 1
  phiên chạy liên tục bằng fp (không cần: trạng thái ACTIVE/DONE đã lo việc "giao dịch mới" trong 1 phiên; fp chỉ
  cần cho trường hợp qua reboot).
- `CMD_READ_TOTAL` đổi `'6'`→`'7'`; `TOTAL_DECIMALS` đổi `2`→`3` (đơn vị tổng CHÍNH LÀ mL, làm `mlToTotalUnits`
  thành phép đồng nhất). `CMD_READ_COUNT` đặt `'\0'` (không dùng `'7'` nữa vì trùng totalizer) — hạ tầng
  `PUMP_HAS_COUNTER` giữ lại (code `reconcile()` không đổi) nhưng không còn ứng viên lệnh nào để bật; bỏ biến
  thể test `test_integration_counter` (không còn ý nghĩa để test).
- `pump_sim.ino` + `test/host/fake_hw.cpp` viết lại theo đúng khung thật (dùng chính các gói ví dụ ở §14.3 làm
  test vector) — bộ test host (`firmware/test/run_tests.sh`) chạy lại **XANH TOÀN BỘ**: `test_logic` 63/63,
  `test_integration` 12/12 × 2 cấu hình. Trong lúc viết lại bắt được VÀ SỬA 2 lỗi thật trước khi chạm phần cứng:
  (1) `parseTxn` cũ trộn `status` vào fingerprint, làm 2 lần đọc "đang bơm"/"xong" của CÙNG 1 giao dịch bị coi là
  2 giao dịch khác nhau; (2) bộ giả lập trụ ban đầu encode lít theo đơn vị mL thay vì centilít, gây sai lệch 10
  lần trên trường lít (6,45L hiện thành 64,50L) — nếu không bắt ở tầng test thì sẽ sai cả đối soát đồng hồ tổng
  lẫn số tiền hiển thị ngoài trạm thật.
- `firmware/README.md` cập nhật mục giao thức + đối soát + test harness theo đúng trên.

**CHƯA làm** (nằm ngoài phạm vi đợt sửa này, cần quyết định riêng):
- Lớp 2-3 (tái dựng giao dịch bị `;` từ lần đọc "đang bơm" cuối, so khớp lại bằng totalizer — §6/§7b mục "Lớp
  2-3 CHƯA CÓ"). Hiện dựa hoàn toàn vào lớp 4 (đối soát 15 phút) để không mất tiền âm thầm — ĐÚNG nhưng chậm hơn.
- Không mô phỏng chuỗi khởi động S1→S2→S9 của master gốc (xem lý do ở §14.9) — nếu capture sau này cho thấy trụ
  THẬT SỰ cần chuỗi này để "mở khoá" (chứ không chỉ là quét bình thường trùng hợp lộ ra state cũ) thì phải thêm
  lại.
- Không tự nhân hệ số cho giá hiển thị sai đơn vị trên app hiện tại (§14.3) — cần xác nhận với backend/SeenPro
  trước, việc đó nằm ở tầng tích hợp SeenPro (`backend/.../integration/seenpro/`), không phải firmware RS485 này.

### 14.11. Còn mở — hỏi chú / bắt thêm capture

1. Trụ địa chỉ ≥ 10 (trạm > 9 trụ) đánh địa chỉ thế nào — xem thêm §14.12 mục 1 (tối đa 8 trụ).
2. Ý nghĩa đầy đủ của `S<digit>` ở lệnh 4/lệnh 7 khi MASTER gửi (S1 lúc khởi động là gì; sao có lúc S0/S2/S9).
   Riêng thao tác đọc lệnh 7 ngay sau trạng thái `x9` (đổi giá) — gọi tắt "Total+9" — CHƯA có log nào bắt được
   trong 2 đợt capture; xem §14.12 mục 5 (đã thêm log raw để đợt capture sau tự bắt được).
3. `status[0]` — tên biến đúng bằng "daucham" theo source 2022 (§14.12 mục 2), nhưng GIÁ TRỊ/Ý NGHĨA ở giao thức
   thật (không còn là số chữ số thập phân, vì lít đã cố định 2 số lẻ) vẫn hoàn toàn [Unknown].
4. Trạng thái `x7` có đúng là "nhấc vòi/xin bơm" không; bảng mã trạng thái đầy đủ ngoài 0/2/7/8/9.
5. Lệnh 6 là gì; lệnh 7 có reset theo ca không; theo vòi hay gộp cả trụ (trụ capture chỉ có 1 vòi).
6. ~~Lệnh 2/8/9 còn là lệnh ghi thật không~~ — CHƯA xác nhận được bằng capture (vẫn chỉ nghe thụ động), nhưng
   KHÔNG CÒN LÀ CÂU HỎI CẦN TRẢ LỜI TRƯỚC KHI RA TRẠM: đã chốt làm chính sách an toàn — firmware tuyệt đối không
   gửi 2/8/9 bất kể câu trả lời là gì (whitelist `isSendableCmd()`, §14.12 mục 3). Vẫn hỏi chú nếu có dịp, chỉ để
   biết thêm, không phải để mở khoá tính năng nào.
7. Trụ có đọc lại được giao dịch cũ theo mã bơm không ("đồng bộ sổ" vs chỉ "poll nhanh + đối soát" như hiện tại).

### 14.12. Review trước khi lên phần cứng (2026-12-20) — bổ sung từ chú

- **1. Tối đa 8 trụ, địa chỉ 1-8.** Khớp với việc master gốc chỉ quét 2→3→…→8→1 (§14.2) — giờ hiểu đây là giới
  hạn CỦA GIAO THỨC/PHẦN CỨNG đời này, không chỉ là cấu hình riêng của máy demo. MAXSLAVE=16 từng thấy trong SD
  dump (§5) nhiều khả năng thuộc đời máy CŨ khác. Áp dụng: cảnh báo lúc boot nếu cấu hình > 8 trụ
  (`PUMP_COUNT_SOFT_MAX` trong `poller.h`, log ở `seengate.ino`) — CHƯA ép cứng (không đủ tự tin để chặn hẳn một
  cấu hình có thể vẫn chạy được), xem §14.13.
- **2. `status[0]` = "daucham"** theo đúng tên biến `b[18]` trong source 2022 Slave_ESP (§4 cũ/§5f gốc) — xác
  nhận vị trí byte, KHÔNG xác nhận lại được ý nghĩa (xem §14.11 mục 3).
- **3. Whitelist lệnh gửi đi: chỉ 3/4/7; cấm tuyệt đối 2/8/9** (lệnh ghi theo source 2022). Áp dụng ở tầng thấp
  nhất có thể: `PumpBus::request()` (`rs485_pump.cpp`) từ chối thẳng, không đẩy byte nào lên bus, nếu lỡ gọi với
  lệnh ngoài whitelist — xem §14.13.
- **4. Đồng hồ tổng tụt sau mất điện trụ:** tụt < 1 L = BÌNH THƯỜNG (đồng hồ chỉ lưu theo lít chẵn khi mất điện,
  §14.9) — không tạo giao dịch bù, log nhẹ (không phải biến cố). Tụt ≥ 1 L = RESET thật — vẫn không tạo giao dịch
  bù (không đủ cơ sở suy lượng đã bơm trước khi tụt), nhưng ghi sự kiện rõ ràng hơn (log `!!!` + báo cáo lên
  backend như cũ). Ngưỡng `RECON_MINOR_DROP_ML` (`fw_logic.h`) = 1000 mL.
- **5. "Total+9" (đọc lệnh 7 ngay sau trạng thái đổi giá x9) chưa có log nào trong 2 đợt capture** — không đủ dữ
  liệu để code theo. Đã thêm 2 việc để đợt capture SAU tự thu được: (a) cơ chế ack-echo-theo-trạng-thái
  (`ackDigitFor()`, đã có từ §14.10) tự áp dụng cho MỌI chữ số trạng thái cần ack, kể cả x9, không cần code riêng
  cho "Total+9"; (b) khi ack KHÔNG phải mặc định (tức đang echo một trạng thái đặc biệt — 2/7/9), nên bật log raw
  đầy đủ khung gửi/nhận để dễ đối chiếu sau — xem §14.13 (mục còn làm, chưa áp dụng xong trong 0.7.0).

### 14.13. Đã làm firmware 0.7.0 (2026-12-20) — áp dụng §14.12 + review trước phần cứng

- **Build AVR thật** (arduino-cli local, không chỉ avr-g++ syntax-check): `arduino:avr:mega:cpu=atmega2560`.
  Flash 59.634 B / 253.952 B (23%), RAM toàn cục 4.755 B / 8.192 B (58%) — dưới ngưỡng 75%, KHÔNG cần cắt gì
  (không dùng `String` ở đâu trong `firmware/seengate/` từ trước tới giờ). `--warnings all`: sạch, 0 cảnh báo.
  Build cả biến thể SEENGATE thật (F_CPU 14.7456 MHz): tương tự, 23%/58%.
- **Giao dịch BÙ (lớp 2-3) khi gặp `;`** — `poller.cpp` (`gapCheckNow`, `commitGapFill`) + `fw_logic.cpp`
  (`buildGapTxn`, `buildGapTxnJson`): đọc lệnh 7 NGAY khi (a) thấy status vừa chuyển sang `x2` nhưng tiền/lít là
  `;` (không đọc được số nào — `peekStatus()` vẫn đọc được 2 ký tự trạng thái dù `parseTxn()` đã từ chối cả
  khung), hoặc (b) SAU MỌI lần chốt x2 bình thường (double-miss ngay trong lúc xử lý). Không đợi cửa sổ 15 phút.
  Giá/metadata suy từ ảnh chụp lần đọc "đang bơm" (status[1]='8') gần nhất còn nhớ (`last18` mỗi trụ) — gửi KÈM
  trong JSON của CHÍNH giao dịch bù (`"gapFill":true,"gapMeta":{...}`), KHÔNG tạo giao dịch riêng. Backend đã
  đọc/lưu 2 field này từ §14.14 (V7, 2026-12-20) — lúc viết đoạn này (0.7.0, mục trên) còn bỏ qua, xem lịch sử.
  Test replay đúng kịch bản capture_20261219_162013.txt (`test/test_integration.cpp`,
  `replay_capture_20261219_double_sale_with_wiped_first_txn`): lần 1 (835.000đ/16,70 L hiển thị cuối, bị xoá)
  → bù đúng 16,705 L (835.250đ, từ chênh đồng hồ tổng) kèm metadata lần "đang bơm" cuối; lần 2 (590.000đ/11,80 L)
  đi qua đường bình thường, không bị ảnh hưởng.
- **Whitelist lệnh gửi** — `pump_protocol.h` (`isSendableCmd()`) + `rs485_pump.cpp` (`PumpBus::request()` từ chối
  ngay, không đẩy byte nào lên bus, nếu `cmd` ngoài {3,4,7}; log `!!! CHAN`).
- **S2 chỉ gửi sau khi SD ghi xong** — `poller.cpp`: `ackIfNotPendingCommit()` bỏ qua việc cập nhật ack khi
  `status[1]==TXN_STATUS_DONE`; ack đó chỉ được đặt SAU `txq::main.enqueue()` thành công, trong `commit()`
  (dòng 109-110) và `commitGapFill()` (dòng 139) — tránh ack sớm rồi mất dữ liệu nếu SD lỗi/mất điện giữa chừng.
- **Khởi động: đọc lệnh 7 + lệnh 4 mỗi trụ TRƯỚC khi vào vòng quét** — `poller.cpp` (`Phase::BootPrice`/
  `Phase::BootTotal`, bắt đầu từ `poller::begin()`). CHỈ đọc + log (không lấy làm mốc cửa sổ ngay): nếu trụ đang
  hiển thị 1 giao dịch TỪ TRƯỚC lúc lắp MASTER mà lấy mốc ngay lúc này, lít của giao dịch đó bị "nuốt" vào mốc
  rồi cộng thêm lần nữa khi giao dịch được chốt bình thường → báo EXCESS giả ngay cửa sổ đầu tiên (bắt được bởi
  chính bộ test khi thử literal theo §14.9's mô tả). Mốc THẬT vẫn lấy ở cơ hội đầu tiên trụ rảnh trong vòng quét
  thường, như từ 0.6.0.
- **Timeout 50 ms** (`rs485_pump.h`, từ 150 ms — khớp §14.7: trụ thật trả lời 16,5-19,6 ms, 50 ms là ~2,5x biên
  an toàn). **Địa chỉ offline chỉ hỏi lại mỗi 3 giây** (`OFFLINE_RETRY_MS` trong `poller.h`), không hỏi mỗi vòng
  300 ms nữa — `poller.cpp` Idle-phase bỏ qua các địa chỉ đã offline mà chưa tới hạn hỏi lại.
- **Cảnh báo (không ép cứng) khi cấu hình > 8 trụ** — `seengate.ino` setup(), so với `PUMP_COUNT_SOFT_MAX`.
- **Mạng không chặn vòng quét — xác nhận, có bảo lưu:** `poller::tick()`/`uploader::tick()`/`networkTick()` đều
  được gọi MỖI VÒNG `loop()` (seengate.ino, hàm `loop()`), không có vòng nào chờ nhau. NHƯNG `Ethernet.begin()`
  (chế độ DHCP, dev-only) vẫn là lệnh CHẶN bên trong `setup()` — có thể mất tới `DHCP_TIMEOUT_MS`=6000 ms TRƯỚC
  KHI `loop()` (và do đó `poller::tick()`) chạy lần đầu, vì `setup()` chạy xong mới tới `loop()` (Arduino đơn
  luồng) — đổi thứ tự gọi `poller::begin()`/`networkBegin()` bên trong `setup()` KHÔNG đổi được điều này. Nhánh
  **IP TĨNH (production, §12.3) không có vấn đề này** — `Ethernet.begin(mac, ip, dns, gateway, subnet)` không
  thương lượng DHCP, gần như tức thời. Đây là lý do GỐC production bắt buộc IP tĩnh, không phải chỉ để tránh
  delay khi MẤT mạng giữa chừng (`networkTick()`, không chặn — đã đúng từ 0.5.0).
- **Log raw khi ack chuyển sang trạng thái đặc biệt (7/9)** — `poller.cpp` (`ackIfNotPendingCommit()`): log
  `trangThai`/tiền/lít thô ngay lúc chuyển ack, để đợt capture sau tự bắt được "Total+9" nếu nó xảy ra thật
  (§14.12 mục 5) — không cần code riêng cho tình huống đó, cơ chế ack-echo chung đã tự xử lý.

### 14.14. Review tiếp theo (2026-12-20, cùng ngày) — đối chiếu `docs/PROTOCOL_CAPTURE_2026-12-19.md`, 3 mục trước
phần cứng

Đối chiếu file capture gốc (giờ đã có trong repo) với §14.1-14.11: khớp hoàn toàn, không phát hiện sai lệch.
§14.12/14.13 (viết từ nội dung chú nhắn trực tiếp, chưa có file) cũng khớp đúng mục 5d/5e/5f/6b của file thật.

- **1. SD write có thật sự nằm trên thẻ trước khi ack không?** Đọc mã nguồn thư viện SD (`utility/SdFile.cpp`):
  `SdFile::close()` tự gọi `sync()` TRƯỚC khi đóng (flush cache ra thẻ thật) — xác nhận bằng mã nguồn, không
  phải đoán. NHƯNG `File::close()` của Arduino SD (lớp bọc ngoài) là `void`, BỎ QUA kết quả `sync()` — API công
  khai không có cách nào biết `sync()` có thành công hay không (giới hạn thật của thư viện, không sửa được từ
  phía gọi). → Thêm bước ĐỌC LẠI để tự xác nhận: `verifyWritten()` (`txqueue.cpp`) so khớp nguyên văn file vừa
  ghi; áp dụng cho cả `FileQueue::enqueue()` (giao dịch) và `txq::savePumpRecord()` (seq/cửa sổ). Phát hiện được
  cả trường hợp `sync()` thất bại âm thầm (rút thẻ/lỗi ghi giữa chừng) mà `close()` không báo. Test mô phỏng
  đúng lỗ hổng đó: `test/host/fake_hw.cpp` (`sdCorruptNextWrite` — "đóng file" bình thường nhưng nội dung trên
  thẻ sai), `test_integration.cpp` (`silent_sd_corruption_detected_by_readback_not_acked_early`) — phát hiện
  ngay, KHÔNG ack, tự thử lại vòng sau, không mất không trùng.
  **Bug tìm được khi viết test này:** `WaitPrice` gọi `GapCheck` NGAY SAU `commit()` bất kể `commit()` có chốt
  được hay không — khi SD lỗi (giao dịch sẽ tự thử lại vòng sau), đồng hồ tổng ĐÃ chạy qua mà `recordedMl` CHƯA
  kịp cộng (vì chốt lỗi) → `GapCheck` tưởng thiếu thật, BÙ NHẦM, rồi vòng sau chốt lại bình thường nữa = 2 giao
  dịch cho cùng 1 lần bơm. Sửa: `commit()` trả `bool`; `WaitPrice` chỉ gọi `GapCheck` khi `commit()` THÀNH CÔNG.
- **2. Lưu totalizer cuối + đối soát lúc boot, test "bơm 10 L lúc mất điện".** `ReconWindow.startTotal` (đã có
  từ 0.6.0, lưu trong `PumpRecord`/SD) CHÍNH LÀ "totalizer cuối, cập nhật sau mỗi lần đối soát" — mỗi lần
  `closeWindow()` đóng cửa sổ, `reconOpen()` ghi lại `startTotal = end` (giá trị totalizer VỪA đọc), nên không
  cần thêm field mới. Việc còn thiếu là: khi phát hiện `DOWNTIME_GAP` lúc đóng cửa sổ (sau khi trụ đã có ít nhất
  1 lần đọc bình thường kể từ boot — bắt buộc, để KHÔNG lặp lại lỗi "nuốt lít giao dịch chưa chốt" của mục boot
  ở §14.13), giờ cũng **BÙ LUÔN bằng giao dịch** (`closeWindow()` gọi `commitGapFill(..., "boot")`), không chỉ
  ghi biên bản đối soát như trước. Không có `last18` ở bước này thì dùng giá đọc lúc khởi động (`bootPrice`,
  cache từ `Phase::BootPrice`) làm nguồn giá dự phòng, không có metadata (`gapMeta`) đính kèm.
  2 test minh hoạ đúng kịch bản đề bài (`test_integration.cpp`):
  - `reboot_mid_window_recovers_hidden_sale_as_gap_fill_txn` (viết lại từ test DOWNTIME_GAP cũ): lần bơm B lúc
    mất điện được GapCheck "immediate" bắt NGAY sau khi lần C (hiện trên màn hình lúc cắm lại) chốt bình thường
    — nhanh hơn, không cần đợi tới nhánh "boot" trong `closeWindow()`.
  - `reboot_with_no_displayed_sale_still_recovers_gap_via_scheduled_close`: màn hình không còn hiện gì (mô
    phỏng đúng "bơm 10 L rồi thôi") → không có giao dịch nào để GapCheck "immediate" bám theo → nhánh "boot"
    trong `closeWindow()` xử lý, sinh đúng 1 giao dịch bù 10 L / 500.000đ (giá 50.000đ/L đọc lúc boot), không
    có metadata (đúng vì không có `last18`).
- **3. Backend: lưu `gapFill`/`gapMeta` + Telegram + không gộp giao dịch bù với giao dịch thường.**
  - Migration `V7__device_transaction_gap_fill.sql`: thêm `gap_fill`, `gap_reason`, `gap_meta_amount`,
    `gap_meta_volume` vào `device_transaction` — **đã chạy thật** trên Postgres dev local (`mvn spring-boot:run`,
    log Flyway: "Migrating schema to version 7 - device transaction gap fill" → "Successfully applied 6
    migrations... now at version v7"). App sau đó dừng ở một lỗi wiring bean — xem §14.15 mục 2 cho nguyên nhân
    CHÍNH XÁC (không phải đoán như ghi ở đây lúc đầu): artefact build cũ còn sót lại, không phải lỗi code mới.
  - `DeviceTransactionNormalizer` đọc `gapFill`(bool, mặc định false)/`gapReason`(cắt 16 ký tự)/`gapMeta.
    lastActiveAmount`/`gapMeta.lastActiveVolume` — CHỈ đọc khi `gapFill=true` (payload sai quy ước gửi kèm
    `gapReason` mà không có `gapFill:true` thì bị bỏ qua, không lưu nhầm).
  - `IngestService`: giao dịch STORED (không phải DUPLICATE) có `gapFill=true` → bắn cảnh báo **NGAY** qua
    `AlertChannel` (Telegram, nếu đã cấu hình `ALERTS_TELEGRAM_ENABLED`) — khác với `DeviceAlertMonitor` (gộp
    theo chu kỳ 15 phút): đây là tín hiệu "lớp 3 vừa bị lỡ 1 lần" nên đáng báo ngay, dù tiền không mất. Log WARN
    `event=device.gap_fill` luôn ghi dù không có kênh Telegram.
  - **Không gộp với giao dịch thường — đúng theo THIẾT KẾ, không cần code riêng:** `deviceTxId` của giao dịch bù
    dùng CÙNG bộ đếm `seq` mỗi trụ như giao dịch thường (`seqFor()`, `poller.cpp`) → luôn duy nhất, không bao
    giờ trùng khoá chống trùng (`device_transaction_tx_id_uq`) với bất kỳ giao dịch nào khác. Test xác nhận:
    `IngestServiceTest.gapFillAndNormalSaleNeverMergeEvenForSamePump` (cùng trụ, 2 txid khác nhau → 2 dòng
    riêng) + `gapFillDuplicateDoesNotReAlert` (gửi lại cùng txid → DUPLICATE, không báo động lần 2).
  - Lỗi Content-Type làm mất body (`IngestRawBodyFilter`, cố định từ §12.9 2026-12-06): áp dụng cho MỌI path
    dưới `/api/v1/ingest/`, tự động che luôn endpoint giao dịch bù (cùng endpoint `/transaction`) — không cần
    sửa gì thêm, chỉ xác nhận lại phạm vi áp dụng.
  - Toàn bộ 152 test backend (`mvn test`) xanh sau các thay đổi trên.

### 14.15. Review v0.8 (2026-12-20/21) — ngưỡng làm tròn bù giả + lỗi khởi động backend + test đầu-cuối thật

- **1. Ngưỡng làm tròn — chênh bao nhiêu thì tạo giao dịch bù?** Trước review này, `gapCheckNow()` và nhánh
  `DowntimeGap` của `closeWindow()` (`poller.cpp`) bù ngay khi `reconcile()` trả `Missing`/`DowntimeGap` với
  `diffMl > 0` — và `reconcile()` (`fw_logic.cpp`) chỉ coi là lệch thật khi `diffMl > reconTolerance(w)`, với
  `reconTolerance = RECON_TOL_BASE_ML(30) + RECON_TOL_PER_SALE_ML(5) × w.sales`. Dung sai này vốn dành cho
  **biên bản đối soát** (báo cáo, không phải quyết định bù) và chỉ +5 mL/giao dịch — trong khi dữ liệu thật cho
  thấy sai số làm tròn thật (màn hình 0,01 L, đồng hồ tổng theo mL) có thể tới ~8 mL/giao dịch (67,98 + 26,47 =
  94,45 L hiển thị vs đồng hồ tổng 94,466 L → 16 mL / 2 giao dịch; 137,06 vs 137,061 → 1 mL / 1 giao dịch). Với
  nhiều giao dịch nhỏ dồn trong 1 cửa sổ 15 phút ở trạm đông khách, +5 mL/giao dịch có thể bị nhiễu làm tròn thật
  vượt qua (vd 12 giao dịch × 8 mL = 96 mL > dung sai cũ 30+5×12=90 mL) → bù giả, Telegram giả.
  **Sửa:** thêm ngưỡng RIÊNG, độc lập với `RECON_TOL_*` (để không bị ảnh hưởng nếu sau này chỉnh dung sai biên
  bản đối soát vì lý do khác): `RECON_ROUNDING_ML_PER_SALE = 20` mL/giao dịch (`fw_logic.h`) và hàm thuần
  `withinRoundingBudget(const ReconWindow& w, int32_t diffMl)` (`fw_logic.cpp`) — `|diffMl| <= 20 × w.sales`.
  Gọi TRƯỚC `commitGapFill()` ở cả 2 nơi (`gapCheckNow()` nhánh "immediate", `closeWindow()` nhánh "boot"
  `DowntimeGap`) — trong ngưỡng thì chỉ log, KHÔNG gọi `commitGapFill()` (= không tạo giao dịch, do đó cũng
  không có Telegram, vì alert chỉ bắn khi backend nhận được 1 giao dịch có `gapFill=true`). KHÔNG đụng tới biên
  bản đối soát (`buildReconJson`/`reconShouldReport`) — vẫn gửi báo cáo bình thường, chỉ chặn riêng quyết định
  BÙ BẰNG GIAO DỊCH.
  **Không cộng dồn phần dư qua nhiều cửa sổ:** `withinRoundingBudget()` tính thẳng từ `w.sales`/`diffMl` hiện có
  của cửa sổ đang xét mỗi lần gọi — không có biến "dư tích luỹ" riêng nào mang từ cửa sổ này sang cửa sổ khác.
  Khi một cửa sổ đóng (`closeWindow()`), `reconOpen()` luôn mở cửa sổ MỚI với `startTotal = end` (giá trị đồng hồ
  tổng VỪA đọc được), không phải `startTotal` cũ cộng phần dư bị bỏ qua — nên phần dư làm tròn của cửa sổ trước
  biến mất cùng cửa sổ đó, không có cách nào tích luỹ. Với `gapCheckNow()` (không đóng/mở cửa sổ), `diffMl` vẫn
  được `reconcile()` tính lại từ đầu (`total hiện tại - startTotal` trừ `recordedMl` hiện tại) mỗi lần gọi, cũng
  không có bộ nhớ dư riêng.
  Test (`fw_logic` — `test_logic.cpp`): `within_rounding_budget_scales_with_sales_count_in_window` (biên đúng
  `20 × sales`, kể cả `sales=0` → ngưỡng 0, và trị tuyệt đối cho `diffMl` âm).
  Test tích hợp (`test_integration.cpp`, đúng 3 chuỗi theo yêu cầu):
  - `replay_real_rounding_noise_94450_vs_94466_no_gap_fill` (16 mL/2 giao dịch) và
    `replay_real_rounding_noise_13706_vs_137061_no_gap_fill` (1 mL/1 giao dịch) — **lưu ý trung thực:** với đúng
    2 số liệu nhỏ này, dung sai đối soát CŨ (`reconTolerance`) vốn đã đủ lớn (40 mL và 35 mL) nên `reconcile()`
    tự ra `Ok`, chưa chạm nhánh `withinRoundingBudget()` mới — 2 test này xác nhận ĐÚNG như đề bài "0 giao dịch
    bù" nhưng KHÔNG chứng minh ngưỡng mới có tác dụng gì (nó vốn đã không bù kể cả trước khi sửa).
  - `rounding_noise_breaches_old_recon_tolerance_but_not_new_rounding_budget` — test THÊM để chứng minh ngưỡng
    mới thật sự cần thiết: lặp lại ĐÚNG tỷ lệ nhiễu 8 mL/giao dịch đo được thật nhưng 12 lần (96 mL) — dung sai
    đối soát CŨ cho 12 giao dịch chỉ 30+5×12=90 mL < 96 mL → NẾU không có `withinRoundingBudget()`, bản 0.7.0 đã
    bù giả tại đây. Ngưỡng mới 20×12=240 mL >> 96 mL → không bù, đúng là nhiễu làm tròn. Test khẳng định cả
    `gapFillTxnCount()==0` lẫn log `withinRoundingBudget` thật sự được in ra (nhánh mới có chạy, không phải tình
    cờ đi qua nhánh `Ok` cũ).
  - `replay_capture_20261219_double_sale_with_wiped_first_txn` (bài 3, §14.8/14.10) **không đổi hành vi**: lúc
    phát hiện giao dịch bị xoá, `w.sales = 0` (chưa giao dịch nào chốt được trong cửa sổ) → ngưỡng mới = 20×0 = 0
    → `diffMl = 16705 mL > 0` vẫn vượt ngưỡng (0), vẫn bù đúng 16,705 L / 835.250 đ như cũ. Đã rerun, vẫn PASS
    nguyên 13 check.
  Toàn bộ `firmware/test/run_tests.sh`: 70 unit test (342 check) + 18×2 integration test (cả 2 mức DE) — TẤT CẢ
  XANH. Build AVR thật (`arduino-cli compile -b arduino:avr:mega:cpu=atmega2560 --warnings all`): sạch, không
  warning, 61.296 byte flash (24%), 4.839 byte RAM (59%). `FW_VERSION` → "0.8.0" (`config.h`).
- **2. Lỗi wiring bean khi khởi động backend — nguyên nhân CHÍNH XÁC.** `mvn spring-boot:run` báo
  `UnsatisfiedDependencyException` khi dựng bean phụ thuộc `SeenProTransactionProvider`. Gốc rễ: file
  `SeenProTransactionProvider.class` còn sót trong `target/classes` (dấu thời gian 3/10, qua `stat`), KHÔNG CÓ
  `.java` nguồn tương ứng nữa (`find -ipath "*SeenProTransactionProvider*"` chỉ thấy `.class`; `git log --all --
  '**/SeenProTransactionProvider.java'` cho thấy file này bị xoá/đổi tên từ các commit đầu). Nguyên nhân: `mvn
  compile` KHÔNG XOÁ `.class` của source đã bị xoá/đổi tên khi build tăng dần (incremental) — Spring Boot lúc
  quét classpath vẫn thấy `.class` cũ đó và cố đăng ký bean cho nó, dẫn tới lỗi phụ thuộc. **KHÔNG liên quan gì
  tới code gapFill/rounding mới của review này** — artefact cũ từ rất lâu trước, chỉ lộ ra vì lần build này dùng
  classpath cũ. Sửa: `mvn clean compile` (xoá sạch `target/classes` trước khi biên dịch lại) — xác nhận bằng
  `find target/classes -iname "SeenProTransactionProvider.class"` trả về rỗng sau lệnh trên. Ứng dụng của NGƯỜI
  DÙNG (chạy qua IntelliJ, PID riêng, đã chạy ổn định nhiều giờ ở cổng 8080) không hề bị lỗi này — chỉ bản build
  qua `mvn` trong phiên làm việc này dính classpath cũ.
- **3. Test đầu-cuối thật: POST 1 giao dịch thường + 1 giao dịch bù → DB + Telegram.**
  `IngestEndToEndIT.java` (`vn.gasstation.ingest.application`, cùng gói với `IngestService` để dùng được
  constructor test package-private nhận thẳng `AlertChannel`) — đi qua ĐÚNG lớp HTTP thật bằng
  `MockMvc.standaloneSetup(new IngestController(service)).addFilter(new IngestRawBodyFilter())
  .setControllerAdvice(new IngestExceptionHandler())`: không mock `IngestService` (khác `IngestApiTest`, dùng
  `@WebMvcTest` + mock service), không cần `@SpringBootTest` (repo này cố tình không dùng, tránh nạp toàn bộ
  context chỉ để test 1 luồng) — Postgres THẬT, schema `it_ingest_e2e` riêng (tạo bằng Flyway, xoá ở
  `@AfterAll`), giống hệt khuôn mẫu `JdbcDeviceReconciliationStoreIT`. Content-Type dùng đúng
  `application/json` — ĐÚNG những gì firmware tự đặt ở `buildRequestHeader()` (`fw_logic.cpp`), KHÔNG phải
  `application/x-www-form-urlencoded` (đó là lỗi của curl mặc định/relay ở §12.9, không phải Content-Type
  firmware thật sự gửi). Kết quả xác nhận bằng SQL đọc trực tiếp (không qua store, để không tự kiểm chứng vòng
  tròn): `SELECT count(*) FROM device_transaction WHERE station_code='E2E'` = 2; `... AND gap_fill` = 1;
  `gap_reason` của dòng bù = "immediate"; `AlertChannel` giả bắt được ĐÚNG 1 tin (chứa "BÙ", mã trạm, lý do) —
  không có tin nào cho giao dịch thường. Chạy thật: `GAS_IT_DB_URL=jdbc:postgresql://localhost:5432/gas_dev
  GAS_IT_DB_USER=gas_dev GAS_IT_DB_PASSWORD=gas_dev mvn test -Dtest=IngestEndToEndIT` → PASS.
  **Sửa lại cho đúng (2026-12-21):** `*IT` không nằm trong bộ 152 test chạy bởi `mvn test` thường — mẫu include
  mặc định của Surefire (`**/Test*`, `**/*Test`, `**/*Tests`, `**/*TestCase`) KHÔNG khớp hậu tố `*IT` (đó là quy
  ước dành cho Failsafe/`mvn verify`, repo này không cấu hình riêng); xác nhận bằng cách đếm file
  `target/surefire-reports/*.txt` sau `mvn clean test` (40 file, KHÔNG có `IngestEndToEndIT.txt`) so với sau
  `mvn test -Dtest=IngestEndToEndIT` riêng (41 file, có). Đúng NHƯ các `*IT` khác đã có từ trước trong repo này
  (`JdbcDeviceReconciliationStoreIT`...) — luôn là một nhóm RIÊNG, chạy bằng cách chỉ đích danh `-Dtest=`, không
  tự động gộp vào con số 152. `mvn clean test` (không chỉ đích danh) vẫn 152/152 xanh sau các thay đổi review
  v0.8.0.

### 14.16. v0.8.0 — 2 việc bổ sung (2026-12-21)

- **1. `withinRoundingBudget` đổi công thức: `20 × sales` → `20 × (sales + 1)`.** Lý do nêu ra: `sales=0` (gặp
  `';'` trước khi chốt được giao dịch nào, hoặc cửa sổ "boot" chưa có giao dịch nào) cho ngưỡng CŨ = 0 — về mặt
  CÔNG THỨC, chỉ cần `diffMl > 0` là đủ để bù (150đ lẻ + Telegram giả), vì ngưỡng không có "ngăn" nào ở đúng lúc
  sales=0. `fw_logic.h`/`fw_logic.cpp` (`withinRoundingBudget`): `budget = RECON_ROUNDING_ML_PER_SALE × (w.sales
  + 1)`. `RECON_ROUNDING_ML_PER_SALE` giữ nguyên = 20.
  **Lưu ý trung thực sau khi viết test:** với hằng số hiện tại, `RECON_TOL_BASE_ML=30` (dung sai đối soát có sẵn,
  áp dụng ở MỌI `w.sales` kể cả 0) đã lớn HƠN `RECON_ROUNDING_ML_PER_SALE=20` — nên ở `sales=0`, không có giá trị
  `diffMl` nào vừa đủ lớn để vượt `reconTolerance()` (>30, để `reconcile()` trả `Missing`/`DowntimeGap`) vừa đủ
  nhỏ để nằm trong ngưỡng bù mới (≤20): `reconTolerance()` LUÔN chặn trước. Tức là với các hằng số hiện tại,
  phần "+1" KHÔNG đổi hành vi firmware quan sát được hôm nay — nó sửa cho ĐÚNG VỀ CÔNG THỨC (ngưỡng bù không
  còn ngầm phụ thuộc vào việc `RECON_TOL_BASE_ML` tình cờ lớn hơn `RECON_ROUNDING_ML_PER_SALE`), phòng khi
  `RECON_TOL_BASE_ML` bị hạ xuống sau này vì lý do khác (chỉnh độ nhạy biên bản đối soát) mà không ai nhớ kiểm
  tra chéo sang quyết định bù. Test (`test_logic.cpp`): `within_rounding_budget_scales_with_sales_count_plus_one`
  (biên đúng `20×(sales+1)` ở sales=0/1/2, bài 3 ở mức diffMl thật vẫn vượt ngưỡng dù sales=0). Test tích hợp
  (`test_integration.cpp`): `wiped_txn_before_any_sale_tiny_rounding_noise_no_gap_fill` và
  `reboot_with_tiny_rounding_noise_at_zero_sales_no_gap_fill` (sales=0, diff=5 mL → 0 bù — đúng yêu cầu, dù theo
  lưu ý ở trên là nhờ `reconTolerance()` có sẵn chứ chưa chạm nhánh mới); bài 3
  (`replay_capture_20261219_double_sale_with_wiped_first_txn`) rerun lại, vẫn bù đúng 16,705 L / 835.250 đ (giữ
  nguyên 13 check, không đổi). Toàn bộ `firmware/test/run_tests.sh`: 70 unit test (345 check) + 20×2 integration
  test — XANH. Build AVR: 61.308 B flash (24%), 4.839 B RAM (59%), không warning.
- **2. Chạy app thật bằng `mvn clean spring-boot:run` + curl thật + SELECT thật trên Postgres dev local.**
  Không chạy ở cổng 8080 mặc định vì cổng đó đang là tiến trình IntelliJ CỦA NGƯỜI DÙNG (PID 25289, chạy nhiều
  ngày) — chạy ở cổng 8099 (`-Dspring-boot.run.jvmArguments="-Dserver.port=8099"`, profile `dev`) để không đụng
  tới tiến trình đó. Đăng ký 1 thiết bị test (`E2EV081`) thẳng vào `device_credential` (hash SHA-256 của apiKey
  ngẫu nhiên, đúng thuật toán `ApiKeys.hash()`) để có khoá thật dùng cho curl. Sau khi xong, đã dừng tiến trình
  test (cổng 8099) và xoá sạch dữ liệu test (`device_transaction`/`device_credential` của `E2EV081`) — không để
  lại rác trên DB dev.
  - `curl -X POST http://localhost:8099/api/v1/ingest/transaction -H "X-Station-Id: E2EV081" -H "X-Api-Key:
    <key>" -H "Content-Type: application/json" -d '<JSON giao dịch thường>'` →
    `{"ok":true,"duplicate":false,"status":"STORED","deviceTxId":"E2EV081-01-500001","notes":[],
    "quarantineId":null}`.
  - Cùng lệnh với body giao dịch bù (`"gapFill":true,"gapReason":"immediate","gapMeta":{...}`) →
    `{"ok":true,"duplicate":false,"status":"STORED","deviceTxId":"E2EV081-01-500002", ...}`.
  - `SELECT device_tx_id, amount, volume, gap_fill, gap_reason, gap_meta_amount, gap_meta_volume FROM
    device_transaction WHERE station_code='E2EV081'` → đúng 2 dòng, dòng `500002` có `gap_fill=t`,
    `gap_reason=immediate`, `gap_meta_amount=835000.00`, `gap_meta_volume=16.700`.
  - `SELECT count(*) FILTER (WHERE gap_fill), count(*) FROM device_transaction WHERE station_code='E2EV081'` →
    `gap_fill_count=1, total_count=2`.
  - Log app thật xác nhận đúng dòng bắn cảnh báo (Telegram tắt mặc định ở máy dev, nhưng đây CHÍNH LÀ code path
    gọi `AlertChannel` khi bật): `event=device.gap_fill station=E2EV081 txId=E2EV081-01-500002 ... reason=immediate`
    — chỉ xuất hiện 1 lần, đúng cho giao dịch bù, KHÔNG xuất hiện cho giao dịch thường (`500001`).
  - **Thêm "clean" vào script build/deploy:** `backend/Dockerfile` — `mvn -q -B -DskipTests package` →
    `mvn -q -B -DskipTests clean package`. Lưu ý: build Docker multi-stage vốn luôn COPY source vào layer SẠCH
    mỗi lần (không có `target/classes` cũ sót lại giữa các lần build), nên lỗi stale-class ở §14.15 mục 2 thực
    ra KHÔNG tái hiện được qua đường Docker/Render — chỉ xảy ra với `mvn compile`/`mvn test` lặp lại nhiều lần
    trên CÙNG một `target/` cục bộ (đúng như đã root-cause). Thêm `clean` ở đây vẫn đúng theo yêu cầu (phòng xa,
    chi phí gần như 0 trong Docker build vốn đã chạy trong container mới), không có tác dụng phụ. Cũng cập nhật
    `README.md` (lệnh chạy dev `mvn spring-boot:run` → `mvn clean spring-boot:run`) vì đó chính là lệnh đã gây
    lỗi thật trong phiên làm việc này.
