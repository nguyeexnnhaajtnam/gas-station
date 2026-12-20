# Giao thức master ↔ trụ — kết quả bắt gói thật (2026-12-19)

> Nguồn: nghe lén bus RS485 trong **vali demo** (SEENGATE master firmware gốc + 1 bo trụ thật + encoder), USB–RS485 kẹp song song, Serial Monitor 115200.
> Nhãn: **[Verified]** = thấy trực tiếp trong log, đối chiếu được với màn hình trụ · **[Inference]** = suy luận, cần chú xác nhận / bắt thêm.
> ⚠️ Giao thức thật **khác hẳn** giả định trong `pump_protocol.h` + `pump_sim`. Phải viết lại phần giao thức trước khi ra trạm.

## 1. Lớp vật lý
- **115200 baud, 8N1** — [Verified] (đọc ra ASCII sạch; khớp lời chú + thạch anh 14.7456 MHz). Không phải 9600.
- Khung: `<` … `>` ASCII. **Không thấy checksum** trong khung nào — [Verified].

## 2. Câu hỏi của master
Dạng: `<` **địa chỉ (1 chữ số)** + **lệnh (1 chữ số)** + `S` + **1 chữ số** + `>`
- Ví dụ `<13S0>` = trụ 1, lệnh 3, `S0`. **Địa chỉ 1 chữ số**, không phải `<013>` — [Verified].
- Master quét vòng **2 → 3 → … → 8 → 1** liên tục (8 địa chỉ). Trụ không tồn tại thì im — [Verified].
- Chữ số sau `S`: thấy `S0` (hỏi thường), `S1` (lệnh 7 lúc dò/khởi động), `S2` (lệnh 4 lúc khởi động; lệnh 7 sau khi bơm xong), `S9` (lệnh 3 ngay sau khởi động). Ý nghĩa **chưa rõ** — [Inference: cờ trạng thái phía master].

## 3. Lệnh 3 — đọc màn hình / giao dịch hiện tại
Trả lời: `<` addr(1) + **TIỀN (8 ký tự)** + **LÍT (8 ký tự)** + **TRẠNG THÁI (2 chữ số)** + `>` → 19 ký tự trong ngoặc.
- **Chữ số đảo ngược: hàng đơn vị đứng TRƯỚC** — [Verified].
- **`:` = ô trống** (xoá số 0 vô nghĩa ở đầu; `:` = mã ASCII ngay sau `9`, tức giá trị 10 = tắt) — [Verified qua đối chiếu].
- Lít có **2 chữ số thập phân** — [Verified].

Đối chiếu với màn hình:

| Gói thô | Tiền (đảo lại) | Lít (đảo lại) | TT | Màn hình trụ |
|---|---|---|---|---|
| `<15613161:8976::::20>` | `1613165` | `67.98` | 20 | **1.613.165đ / 67,98 L** ✅ |
| `<1331826::7462::::12>` | `628133` | `26.47` | 12 | 26,47 × 23.730 = **628.133** ✅ |
| `<1000212::398:::::10>` | `212000` | `8.93` | 10 | 212.000 / 23.730 = 8,93 ✅ |
| `<1::::::::::::::::20>` | trống | trống | 20 | màn hình vừa xoá về 0 |
| `<10003586:60731:::22>` | `6853000` | `137.06` | 22 | 137,06 × 50.000 = **6.853.000** ✅ (lít 5 chữ số vẫn nằm gọn trong ô 8 ký tự) |

### Trạng thái (2 chữ số) — [Inference từ 2 lần bơm + 1 lần đổi giá]
**Chữ số sau = trạng thái:** `0` nghỉ · `8` đang bơm · `2` vừa dừng/xong · `9` vừa đổi giá.
**Chữ số đầu: CHƯA RÕ.** Giả thuyết "cờ lật 1↔2 mỗi giao dịch" **đã bị bác** ở log bơm 2 lần liền (lần 2 không lật: `10 → 18 → 12`). Bảng dưới chỉ giữ để tham khảo:

| Lần bơm | Trước | Đang bơm | Xong | Nghỉ |
|---|---|---|---|---|
| 26,47 L | `20` | `18` | `12` | `10` |
| 137,06 L | `10` | `18` → `28` | `22` | `20` |

- Cờ lật có lúc ngay đầu lần bơm, có lúc sau lần đọc đầu tiên → **chưa rõ thời điểm lật**.
- Ý nghĩa: phát hiện "có giao dịch mới" kể cả khi 2 lần bơm cùng số tiền; nhưng chỉ mod 2 → **sót đúng 2 lần thì cờ trùng** → vẫn cần totalizer (lệnh 7).
- Khi chuyển sang `x2` (xong) master gửi `<17S2>` (đọc đồng hồ tổng).

### Luồng đổi giá — [Verified trình tự, Inference ý nghĩa S9]
`<13S0>` → `<1…::::19>` (trụ báo đổi giá) → master `<14S0>` → trụ `<150000S9>` (giá mới 50.000, kèm `S9`) → master `<13S9>` → trụ về `…10`. Có vẻ `S9` = báo / xác nhận đổi giá.
- **Lúc `18`, tiền và lít lệch nhau ~0,1–0,3%** (vd 282.627đ vs 11,94 L × 23.730 = 283.336). Đây chính là bệnh "19980 vs 20000": **chỉ chốt giao dịch khi trạng thái = 12/10 và đọc 2 lần giống nhau.** Lúc `12`, tiền = lít × giá **chính xác**.

## 4. Lệnh 4 — giá
`<14S2>` → `<123730S0>` → addr `1` + **giá 5 chữ số `23730`** (thứ tự thường, không đảo) + `S0`. Khớp màn hình 23.730 — [Verified].

## 5. Lệnh 7 — đồng hồ tổng lít (totalizer)
`<17S1>` → `<1158300000S0>`; sau 2 lần bơm (67,98 + 26,47 L) → `<17S2>` → `<1158394466S0>`.
- 9 chữ số, thứ tự thường, **đơn vị mL**: 158.300,000 L → 158.394,466 L.
- Chênh **94,466 L ≈ 67,98 + 26,47 = 94,45 L** (lệch 16 mL do màn hình làm tròn 0,01 L).
- Lần bơm 137,06 L: `<1158394466S0>` → `<1158531527S0>`, tăng **137,061 L** = đúng số lít → **lệnh 7 = đồng hồ tổng lít, độ phân giải 1 mL — [Verified]**. Đây là "oracle" cho đối soát lớp 4.
- Lệnh 6: **chưa thấy** trong log.

## 5b. Thời gian quét — [Verified, log `capture_20261219_161506.txt`, mốc giờ chính xác ms]
- Trụ trả lời sau **16,5–19,6 ms** tính từ đầu câu hỏi (câu hỏi 6 byte ≈ 0,5 ms, câu trả lời 22 byte ≈ 1,9 ms ở 115200).
- Master gốc gửi câu kế tiếp **45–50 ms** sau khi nhận trả lời.
- Địa chỉ không có trụ: master chờ **~332–335 ms**; cứ ~3 s có 1 lần **~398–420 ms** (master bận việc khác ~65 ms).
- 1 vòng 8 địa chỉ = **2,40–2,47 s** → trụ thật chỉ được hỏi mỗi ~2,45 s. Đây là cơ chế gây mất mã.
- → Firmware mới: timeout **50 ms** là an toàn (~2,5× trường hợp chậm nhất). Chỉ hỏi trụ có cấu hình → 1 vòng chỉ vài chục ms.

## 5c. Bơm liền tay — tái hiện lỗi mất mã [Verified]
Log `capture_20261219_160528.txt`. Thao tác thật (người test kể lại): **lần 1** bơm rồi dừng → **lần 2** bấm chạy rồi dừng ngay (0 L) → **lần 3** chạy một chút rồi dừng.
1. Lần 1 đang bơm: đọc được `18.33 L / 916.500đ` (status 18).
2. Lần đọc kế tiếp (2,4 s sau) đã là lần 2: `<1;;;;;;;;;;;;;;;;12>` — **số cuối của lần 1 đã bị thay**. Master gửi `<13S2>` → `<1;;;;;;;;;;;:::::10>`.
   - `;` (mã ASCII sau `:`). **Sửa lại sau mục 5e:** `;` không chỉ là "huỷ", mà là **"số của giao dịch đã bị xoá vì giao dịch mới bắt đầu trước khi master xác nhận"**.
3. Master gốc **không đọc đồng hồ tổng sau lần 1** (chỉ đọc `<17S2>` sau lần 3) → **số cuối lần 1 không có ở đâu trong lệnh 3**.
4. Lần 3 chốt: `<1005016::1221::::12>` = **12,21 L / 610.500đ**.
5. **Đồng hồ tổng cứu được lần 1:** 158.531,527 → 158.562,062 = **30,535 L**; trừ lần 2 (0 L) và lần 3 (12,21 L) = **18,325 L ≈ 18,33 L** → lần 1 ≈ **916.250đ**.
→ Bằng chứng trực tiếp cho thiết kế "không mất tiền âm thầm": lệnh 3 có thể lỡ số cuối, **totalizer (lệnh 7) đối soát ra đúng phần bị lỡ**.

## 5d. Khởi động master — [Verified trình tự, log `capture_20261219_161841.txt`]
**Khởi động ~1 phút [Verified, người test xác nhận cắm điện ngay sau khi chạy script]:** script 16:18:41, gói đầu 16:19:39 (~58 s). Giả thuyết mạnh: `Ethernet.begin(mac)` chờ DHCP, timeout mặc định của thư viện là 60 s (vali không cắm mạng). → Firmware mới: **quét trụ trước, mạng chạy nền không chặn**, IP tĩnh.
1. `<n7S1>` cho n = 1→8 (đọc totalizer). Trụ 1: `<1158562000S0>`.
2. `<14S2>` → `<150000S0>` (giá 50.000).
3. `<13S9>` → `<1005016::1221::::10>` (giao dịch cũ 12,21 L vẫn còn trên màn hình).
4. ~4 vòng tiếp theo: trụ 1 hỏi `13S0`, các địa chỉ trống vẫn hỏi `x7S1` (thử lại totalizer). Sau đó bỏ, chuyển sang `x3S0`.

**Phát hiện quan trọng — totalizer bị cắt khi mất điện:** trước khi rút điện là `158562062`, sau khi cắm lại là `158562000` (**mất 62 mL, tròn về lít**). Lần khởi động đầu cũng là `158300000` (tròn lít). → Bo trụ có vẻ chỉ lưu totalizer theo **lít chẵn** khi mất điện [Inference mạnh].
→ Đối soát phải **chấp nhận totalizer tụt < 1 L sau khi trụ mất điện**, không báo động sai, và không tạo giao dịch bù < 1 L.

## 5e. Bơm 2 lần thật, liền tay — [Verified, log `capture_20261219_162013.txt` + ảnh màn hình trụ]
Thực tế: **lần 1 = 16,70 L / 835.000đ**, **lần 2 = 11,80 L / 590.000đ** (giá 50.000). Ảnh màn hình chụp ngược, xoay 180° mới đọc được.
| Giờ | Gói | Ý nghĩa |
|---|---|---|
| 41.055 | `<1005016::1221::::17>` | **trạng thái `x7` mới**: có vẻ = nhấc vòi / xin bơm |
| 43.502 | master `<13S7>` → `…10` | master xác nhận `S7` |
| 45.985 | `<10:::::::000:::::10>` | màn hình về 0 (0đ / 0,00 L) |
| 48.384 | `<1005595::4911::::18>` | đang bơm 11,94 L |
| **50.847** | `<1000538::0761::::18>` | **835.000đ / 16,70 L — số cuối lần 1, nhưng vẫn mang trạng thái `18`** |
| 53.312 | `<1;;;;;;;;;;;;;;;;12>` | đã sang `x2`, nhưng số bị thay bằng `;` |
| 53.359–53.494 | `<14S0>`→`<150000S2>`, `<13S9>`→`…;…12`, `<13S2>`→`…;…10` | master xác nhận; **trụ giữ `x2` đến khi nhận `S2`** |
| 56.029–58.495 | `…18` | lần 2 đang bơm |
| 21:00.894 | `<1000095::0811::::12>` | **lần 2 chốt: 590.000đ / 11,80 L** ✅ |
| 01.185 | `<17S2>` → `<1158590505S0>` | đọc totalizer |

**Kết luận:**
1. **Master gốc làm mất lần 1 (835.000đ)**: chỉ thấy số cuối khi trạng thái còn `18`, đến lúc `x2` thì số đã thành `;`.
2. **Totalizer khớp:** 158.590,505 − 158.562,000 = **28,505 L** = 16,70 + 11,80 (lệch 5 mL do làm tròn) → giao dịch bù = 28,505 − 11,80 = **16,705 L ≈ 835.250đ** (lệch 250đ do làm tròn — đúng như đã cảnh báo).
3. Số cuối lần 1 **nằm trên đường truyền ít nhất 2,4 s** (từ 50.847 tới 53.312). Nếu hỏi mỗi vài chục ms thì sẽ bắt được hàng chục lần.
4. Hỏi lần 2 có `x7` không thì log không thấy (có thể lọt giữa 2 lần hỏi).

## 5f. Đối chiếu source 2022 (`SEENPRO/Slave_ESP`) — bản giao thức CŨ
Source 2022 là kiến trúc cũ: mỗi trụ có 1 ESP (Slave_ESP) nói chuyện với bo trụ ("CB") ở **9600**, câu hỏi **không có đuôi `S`** (`<13>`). Bản đang chạy trong vali (115200, `<13S0>`) **mới hơn, không có source**. Source cũ chỉ dùng để gợi ý:
- **Lệnh 3, cùng bố cục:** `b[1]` địa chỉ, `b[2..9]` tiền đảo, `b[10..17]` lít đảo, bỏ `:`. **`b[18]` tên biến là `daucham` (dấu chấm)** = chữ số đầu của "trạng thái" mà ta chưa rõ; `b[19]` = trạng thái.
- **Bảng trạng thái cũ:** 0/1 online, 2 xong (đọc tổng lít → gửi server → gửi `<19` + giờ server `>` cho trụ), 3 đang chờ, 4 đang dùng bàn phím, 6 in số tổng, 7 in lần bơm không giờ, 8 in lần bơm có giờ (6/7/8 xác nhận bằng `<131>`). **Khác bản mới** (bản mới `8` = đang bơm) → bảng mã đã đổi, phải hỏi chú.
- **Lệnh cũ:** `2`+giá = **GHI giá**; `4` đọc giá; `5` thông tin công ty; **`6` = tổng lít**; **`7` = tổng ca**; **`8`+số = GHI tổng ca**; `9`+giờ = gửi giờ / xác nhận xong; `a` đọc giờ.
- ⚠️ Hệ quả:
  1. Firmware mới **tuyệt đối không gửi lệnh 2, 8, 9** (lệnh ghi) khi chưa được chú xác nhận.
  2. Nếu bản mới lệnh 7 vẫn là **"tổng ca"** thì nó **có thể bị reset** → đối soát phải xử lý khi số tụt mạnh (coi là reset, không báo mất tiền). Log của ta chỉ cho thấy lệnh 7 tăng đúng bằng số lít bơm, chưa phân biệt được tổng lít hay tổng ca.
  3. Bản cũ gửi tổng lít lên server kèm mỗi giao dịch xong → thiết kế "đối soát bằng totalizer" của ta đi đúng hướng với hệ thống gốc.

## 6. Hệ quả cho firmware (giao agent)
1. `PUMP_BAUD` = 115200; `PUMP_ADDR_WIDTH` = 1; câu hỏi có hậu tố `S<n>` (mặc định `S0` cho lệnh 3).
2. Viết lại parser lệnh 3: 1 + 8 + 8 + 2, **đảo chữ số**, `:` = trống/0, lít 2 số lẻ.
3. Chốt giao dịch theo **trạng thái**: chữ số sau từ `8` → `2`/`0`, không theo giả định cũ `STATUS_DONE='1'`. Giữ luật đọc 2 lần khớp. Lưu cả **cờ lật** (chữ số đầu) để phát hiện giao dịch mới.
3b. Xử lý trạng thái `x9` (đổi giá): hỏi lệnh 4 lấy giá mới. **Chưa rõ** firmware mới có cần gửi `<n3S9>` xác nhận như master gốc không → bắt chước master gốc cho an toàn.
4. Lệnh 7 = totalizer mL (9 số) → dùng cho đối soát; bỏ giả định "lệnh 6 = totalizer" cho tới khi bắt được lệnh 6.
5. Lệnh 4 = giá 5 số.
6. Không có checksum → **kiểm định dạng chặt** (đúng độ dài, đúng ký tự `0–9`/`:`, đúng địa chỉ) trước khi tin dữ liệu.
7. `pump_sim` viết lại cho khớp đúng mấy dạng gói trên (dùng chính các gói thô ở bảng mục 3 làm test vector), kể cả trường hợp `;` và bơm 2 lần liền.
8. **Chỉ hỏi các trụ có cấu hình** (pumpCount), timeout ngắn (vài chục ms ở 115200), địa chỉ không trả lời thì hỏi thưa → mỗi trụ được hỏi nhiều lần/giây thay vì mỗi 2,5 s.
9. **Đọc lệnh 7 (totalizer) mỗi khi thấy trạng thái `x2`** và định kỳ; đối soát Σ lít giao dịch với chênh totalizer → phát hiện + khôi phục giao dịch bị lỡ (như mục 5c).
10. Coi gói có `;` là **"không có số hợp lệ"**: không lấy số từ gói đó. **Lưu lại gói `18` cuối cùng của mỗi trụ**; nếu `x8` → `x2` có `;`, tạo giao dịch "tạm" từ gói `18` cuối rồi **so với chênh totalizer** để chốt (5e: 16,70 L khớp 16,705 L).
11. **Xác nhận bằng cách lặp lại chữ số trạng thái**: `x7`→`<n3S7>`, `x2`→`<n3S2>`, `x9`→`<n3S9>` [Inference mạnh: trụ giữ `x2` đến khi nhận `S2`]. Chỉ gửi `S2` **sau khi đã lưu giao dịch xuống SD** → không mất kể cả khi master khởi động lại giữa chừng.
12. Timeout 50 ms; hỏi trụ có cấu hình liên tục; địa chỉ không trả lời thì hỏi lại thưa (vài giây 1 lần).
13. Khởi động: bắt chước master gốc (`x7S1` → `14S2` → `13S9`). Totalizer tụt < 1 L sau khi trụ mất điện là bình thường (5d).

## 6b. Thông tin vận hành từ chú (19/12)
- Trạm **không chốt ca** → số tổng không bị reset trong vận hành bình thường. Firmware vẫn coi số tụt mạnh là "reset" (ghi sự kiện, không tạo giao dịch bù).
- Nhân viên xem **Total ca**: bấm `Total` (hoặc `*`), rồi bấm `9` để **gửi lên mạng**. Bản cũ có trạng thái `6` = "in số tổng", master xác nhận bằng `<131>`. → Firmware mới **phải nhận ra thao tác này và xác nhận giống master gốc**, nếu không trụ có thể bị treo chờ. **Chưa bắt log** (bài 4, buổi vali tới).

- Chú: **1 master quét tối đa 8 trụ** (địa chỉ 1–8, không có trường hợp ≥10). Gợi ý của chú: "chia khe thời gian" quét 8 trụ, trùng hướng mục 6.8/6.12. Firmware: quét 1–8, tự nhận trụ nào có trả lời, địa chỉ trống hỏi thưa.
- Chú: "trụ hiện **Đang in** xong thì master đã nhận đủ mã bơm". Chưa rõ "Đang in" hiện khi nào (có thể là sau khi master gửi `S2`). ⚠️ Ở bài 3, master vẫn gửi `S2` cho gói `;` → "Đang in" **không chứng minh** đã nhận đúng số. Nghiệm thu phải đối chiếu backend + totalizer, không chỉ nhìn chữ "Đang in".

## 7. Còn mở (hỏi chú / bắt thêm)
- Xác nhận giả thuyết "S<n> = master xác nhận trạng thái n" (S1 lúc khởi động là gì? sao trả lời giá lúc thì `S0`, lúc `S2`, lúc `S9`?). Nếu master **không** gửi `S2` thì trụ có chặn lần bơm sau không?
- Trạng thái `x7` = nhấc vòi / xin bơm?
- Ký tự `;` trong ô tiền/lít nghĩa là gì; chữ số đầu của trạng thái (1/2) nghĩa là gì.
- Bảng mã trạng thái đầy đủ (ngoài 10/12/18/20).
- **Bản mới lệnh 7 là tổng lít hay tổng ca (có bị reset không)? Lệnh 6 còn không?** Lệnh 2/8/9 còn là lệnh ghi không? (xem 5f)