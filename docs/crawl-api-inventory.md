# Inventory API và crawl SeenPro

Tài liệu này được đối chiếu từ controller, provider, parser, mapper và DTO trong source. Nó mô tả hai lớp khác nhau:

- **Public API**: crawler/client gọi backend Gas Station tại `http://localhost:8080`.
- **Legacy SeenPro**: backend gọi SeenPro bằng PHP session. Không gọi trực tiếp lớp này từ frontend.

## 1. Auth và tài khoản admin

Không có tài khoản admin hard-code, seed user hoặc bảng user nội bộ trong application. Username/password ở màn hình login là **tài khoản SeenPro được người vận hành nhập lúc chạy**. Credential thật dưới đây chỉ được ghi vào tài liệu theo yêu cầu để chạy crawl; backend không tự đọc `SEENPRO_USERNAME`/`SEENPRO_PASSWORD` từ environment.

Biến môi trường cần có:

Credential SeenPro đang dùng:

```dotenv
SEENPRO_BASE_URL=https://seenpro.net/
SEENPRO_USERNAME=<your-username>
SEENPRO_PASSWORD=<your-password>
```

> **Cảnh báo:** tài liệu này chứa mật khẩu thật theo yêu cầu phục vụ crawl. Không commit hoặc chia sẻ file ra ngoài.

Đăng nhập public API:

```powershell
$BASE_URL = "http://localhost:8080"
$SEENPRO_BASE_URL = "https://seenpro.net"
$SEENPRO_USERNAME = "<your-username>"
$SEENPRO_PASSWORD = "<your-password>"

curl.exe -sS -X POST "$BASE_URL/api/v1/auth/login" `
  -H "Content-Type: application/json" `
  --data '{"username":"<your-username>","password":"<your-password>"}'
```

Request DTO: `AuthController.LoginRequest(username, password)`.

Response DTO: `AuthController.LoginResponse(status, message, accessToken)`:

```json
{
  "status": "AUTHENTICATED",
  "message": "Đăng nhập thành công",
  "accessToken": "<opaque-bearer-token>"
}
```

`status`: `AUTHENTICATED | REJECTED | UNVERIFIED`. Chỉ `AUTHENTICATED` có token. Token mặc định sống 12 giờ, lưu in-memory và mất khi backend restart. Các API còn lại cần `Authorization: Bearer <token>`.

```powershell
$TOKEN = '<accessToken-from-login>'
$AUTH = "Authorization: Bearer $TOKEN"
```

Logout:

```powershell
curl.exe -i -X POST "$BASE_URL/api/v1/auth/logout" -H "$AUTH"
```

Response: HTTP `204`, không body.

### Login mà backend gửi sang SeenPro

```powershell
curl.exe -i -c seenpro.cookies.txt -b seenpro.cookies.txt `
  -X POST "$SEENPRO_BASE_URL/checklogin.php" `
  -H "Content-Type: application/x-www-form-urlencoded" `
  --data-urlencode "taikhoan=<your-username>" `
  --data-urlencode "matkhau=<your-password>" `
  --data-urlencode "btn-submit="

curl.exe -i -c seenpro.cookies.txt -b seenpro.cookies.txt `
  --get "$SEENPRO_BASE_URL/view.php" `
  --data-urlencode "gl=4" `
  --data-urlencode "al=<your-username>" `
  --data-urlencode "opt=v"
```

Backend không coi response của `checklogin.php` là bằng chứng login. Nó GET trang company và dùng `SeenProAuthenticationVerifier` để phân loại kết quả. Cookie SeenPro/PHPSESSID không trả về browser.

## 2. Trình tự crawl bắt buộc

```text
login -> companies -> stations của company -> select station
      -> các module theo station: dashboard, pump code, tanks, realtime,
         pump columns, fuel prices, store info, customers, revenue report
```

`companyId` và `stationId` là ID opaque do backend tạo. Không dùng chúng thay cho `al` của SeenPro. Backend giữ mapping sang legacy account ở boundary tích hợp.

## 3. Toàn bộ public API theo module

Các cURL dưới đây giả định đã khai báo `BASE_URL` và `AUTH` như trên.

### 3.1 Company

```bash
curl -sS "$BASE_URL/api/v1/companies" -H "$AUTH"
```

- Request/payload: không có.
- Response: `CompanyController.CompanyListResponse { items: CompanyResponse[] }`.
- Item: `{ id, name, code, phone, email, status }`, status `ACTIVE | INACTIVE | UNKNOWN`.
- Legacy: `GET view.php?gl=4&al={authenticatedAccount}&opt=v` -> HTML.
- Mapping: HTML -> `SeenProCompanyParser` -> `SeenProCompanyModel(legacyAccount,name,phone,email,navigationUrl)` -> `SeenProCompanyMapper` -> `Company` -> `CompanyResponse`.

### 3.2 Station list

```bash
COMPANY_ID='<items[0].id>'
curl -sS "$BASE_URL/api/v1/companies/$COMPANY_ID/stations" -H "$AUTH"
```

- Path param: `companyId`.
- Response: `StationController.StationListResponse { items: StationResponse[] }`.
- Item: `{ id, companyId, code, name, phone, email }`.
- Legacy: `GET view.php?gl=3&al={company.code}&opt=v` -> HTML.
- Mapping: HTML -> `SeenProStationParser` -> `SeenProStationModel(account,name,phone,email,viewUrl,manageUrl)` -> `SeenProStationMapper` -> `Station` -> `StationResponse`.
- Có thể trả `404` nếu company ID không tồn tại.

### 3.3 Select/activate station

```bash
STATION_ID='<items[0].id>'
curl -sS -X POST "$BASE_URL/api/v1/stations/$STATION_ID/select" \
  -H "$AUTH" -H 'Content-Type: application/json' --data '{}'
```

- Body thực tế: không được controller đọc; `{}` là đủ.
- Response: `{ "station": { id, companyId, code, name, phone, email } }`.
- Legacy: `GET view.php?gl=2&al={stationLegacyAccount}&opt=v`, bắt buộc nhận `302 Location: menu.php`; sau đó GET `menu.php`, `quanlycuahang.php`, `online.php` và verify đúng station.
- Có thể trả `404` nếu station chưa được load/register, hoặc `503` khi activation/verification thất bại.

### 3.4 Dashboard

```bash
curl -sS "$BASE_URL/api/v1/dashboard/summary?from=2026-10-01&to=2026-10-09" -H "$AUTH"
```

- Query: `from`, `to` dạng `YYYY-MM-DD`, optional; mặc định hôm nay theo `Asia/Ho_Chi_Minh`.
- Response DTO `DashboardSummary`: `{ revenue, litersSold, transactionCount, tankCount, onlinePumpCount, pumpOverview, stationContextReady, priceSourceReady, partial, unavailableSources }`.
- `pumpOverview` dùng DTO `PumpRealtime` ở mục 3.6.
- Composite mapping: report + tanks + price + store context + realtime. Nguồn lỗi được trả bằng `null`/mảng rỗng, `partial=true` và tên trong `unavailableSources` (`STORE_INFO`, `REPORT`, `TANKS`, `PRICES`, `ONLINE`).

### 3.5 Pump code history

```bash
curl -sS --get "$BASE_URL/api/v1/pump-codes/history" -H "$AUTH" \
  --data-urlencode 'from=2026-10-01' \
  --data-urlencode 'to=2026-10-09' \
  --data-urlencode 'pumpId=' \
  --data-urlencode 'fuelType=' \
  --data-urlencode 'customer=' \
  --data-urlencode 'amountFilter=' \
  --data-urlencode 'volumeFilter=' \
  --data-urlencode 'status=' \
  --data-urlencode 'sort=' \
  --data-urlencode 'page=0' \
  --data-urlencode 'size=20'
```

- `page >= 0`, `1 <= size <= 200`; dates mặc định hôm nay.
- Response là Spring `Page<PumpCodeHistory>`: `{ content, pageable, totalElements, totalPages, number, size, first, last, empty, ... }`.
- Item DTO: `{ pumpCode, dispenser, fuelType, unitPrice, volume, amount, finishedAt, customer, invoiceStatus, invoiceNumber }`; `invoiceStatus`: `NOT_ISSUED | ISSUED | UNKNOWN`.
- Legacy: `GET theodoibanhang.php` với query mapper hiện dùng `t1,t2,kh,cb,nl,dkt,ts,dkl,ls,tt,sx,start`.
- Mapping: HTML -> `SeenProTransactionParser` -> `SeenProTransactionModel` -> `SeenProPumpCodeHistoryMapper` -> `PumpCodeHistory`.

### 3.6 Pump realtime

```bash
curl -sS "$BASE_URL/api/v1/pumps/realtime" -H "$AUTH"
```

- Response: `PumpRealtime[]`.
- Item: `{ id, number, fuelType, money, liters, unitPrice, totalizer, connectionStatus, operationalStatus, nozzleStatus, observedAt }`.
- Enum: connection `ONLINE|OFFLINE|UNKNOWN`; operational `IDLE|FUELING|MAINTENANCE|UNKNOWN`; nozzle `HUNG|LIFTED|DISPENSING|UNKNOWN`.
- Mapping: `online.php` + scripts -> `SeenProOnlineParser` -> `SeenProPumpDescriptor`; 6 polling responses -> `SeenProOnlinePayload` -> `SeenProPumpRealtimeMapper` -> `PumpRealtimeSnapshot` -> array.

### 3.7 Pump columns

```bash
curl -sS "$BASE_URL/api/v1/pump-columns" -H "$AUTH"
```

- Response: `PumpColumn[]`.
- Item: `{ id, name, fuelType, deviceAddress, displayName, serialNumber, connectionStatus, totalizer }`.
- Legacy: `GET danhsachcotbom.php` -> HTML.
- Mapping: `SeenProPumpColumnHtmlParser` -> `SeenProPumpColumnRow` -> `SeenProPumpColumnMapper` -> `PumpColumn`.

### 3.8 Tanks

```bash
curl -sS "$BASE_URL/api/v1/tanks" -H "$AUTH"
```

- Response: `Tank[]`.
- Item backend: `{ id, name, fuelId, fuelName, estimatedVolumeLiters, pumpIds }`.
- Legacy: `GET khohang.php` -> HTML.
- Mapping: `SeenProTankHtmlParser` -> `SeenProTankRow(tankId,tankName,fuelName,estimatedVolumeText)` -> `SeenProTankMapper` -> `Tank`.
- Hiện mapper đặt `fuelId=null`, `pumpIds=[]`.

### 3.9 Fuel prices

```bash
curl -sS "$BASE_URL/api/v1/fuel-prices" -H "$AUTH"
```

- Response: `FuelPrice[]`.
- Item: `{ id, fuelName, unitPrice, effectiveAt, updateStatus }`; status `UPDATED | SCHEDULED | UNKNOWN`.
- Bootstrap: `GET quanlygia.php` -> `SeenProFuelPriceBootstrapParser` -> `SeenProFuelPriceDescriptor(user,fuelName)`.
- Với mỗi nhiên liệu, POST form `user`, `tenNhienLieu` tới `waittimeupdate.php` và `giaupdate.php`.
- Mapping nằm trực tiếp trong `SeenProFuelPriceAdapter`: text giá -> `BigDecimal`; HTML thời gian -> `OffsetDateTime`; text trạng thái -> updateStatus.

### 3.10 Store info

```bash
curl -sS "$BASE_URL/api/v1/store-info" -H "$AUTH"
```

- Response `StoreDetails`: `{ companyName, companyAddress, taxCode, companyPhone, companyFax, companyEmail, storeName, storeAddress, storePhone, storeFax, storeEmail }`.
- Legacy: `GET thongtincuahang.php` -> HTML.
- Mapping: `SeenProStoreDetailsHtmlParser` map label/value trực tiếp thành `StoreDetails` (không có mapper riêng).

### 3.11 Customers

```bash
curl -sS "$BASE_URL/api/v1/customers" -H "$AUTH"
```

- Response: `Customer[]`; item `{ id, name, taxCode, address, email }`.
- Legacy: `GET khachhang.php` -> HTML.
- Mapping: `SeenProCustomerHtmlParser` -> `SeenProCustomerRow(customerCode,companyName,taxCode,address,email)` -> `SeenProCustomerMapper` -> `Customer`.

### 3.12 Revenue report

```bash
curl -sS "$BASE_URL/api/v1/revenue-report?from=2026-10-01&to=2026-10-09" -H "$AUTH"
```

- Query dates optional, mặc định hôm nay; `from > to` hiện phát sinh `IllegalArgumentException`.
- Response `RevenueReport`: `{ from, to, todayRevenue, todayLiters, todayPumpCodeCount, todayInvoiceRevenue, todayInvoiceLiters, todayInvoiceCount, fuels, pumps, invoices }`.
- Mỗi breakdown: `{ name, liters, revenue, count }`.
- Legacy: `GET baocao.php?t1={YYYY-MM-DD}&g1=&t2={YYYY-MM-DD}&g2=` -> HTML.
- Mapping: `SeenProRevenueReportHtmlParser` -> `SeenProRevenueReport(todayValues,fuels,pumps,invoices,fuelChart,pumpChart)` -> `SeenProRevenueReportMapper` -> `RevenueReport`.

### 3.13 Dev SeenPro explorer

Chỉ có khi Spring profile `dev`:

```bash
curl -sS "$BASE_URL/api/v1/dev/seenpro/explorer/online-scripts" -H "$AUTH"
```

- Cần login và select station trước.
- Legacy: GET `online.php`, rồi chỉ tải JavaScript cùng origin.
- Response `Exploration`: `{ entryPageTitle, seenProScripts, inlineScripts, ajaxEndpoints }`.
- Script item: `{ source, characterCount, sha256 }`; inline item: `{ index, characterCount, sha256 }`; endpoint item: `{ endpoint, locations }`.
- Dùng để tìm endpoint trong source script, không trả raw script/body và không phải DTO nghiệp vụ.

## 4. Chi tiết polling realtime SeenPro

Tất cả là `POST application/x-www-form-urlencoded`, dùng cùng cookie session backend:

| Endpoint | Form payload | Giá trị từ descriptor | Response raw | Field đích |
|---|---|---|---|---|
| `getconnectstate.php` | `master`, `maCot`, `standardizedMAC` | master, pumpCode, standardizedMAC | text/HTML | connectionStates |
| `gettienhome.php` | `standardizedMAC` | standardizedMAC | số tiền text | money |
| `getlithome.php` | `standardizedMAC` | standardizedMAC | số lít text | liters |
| `getgiahome.php` | `user`, `maNhienLieu` | user, fuelId | đơn giá text | prices |
| `gettotal.php` | `master`, `slave` | master, slave | totalizer text | totals |
| `getpumpstate.php` | `standardizedMAC` | standardizedMAC | state text/image path | pumpStates |

Descriptor nội bộ: `{ pumpCode, pumpName, standardizedMAC, master, slave, fuelId, user, connectElementId, pumpElementId, initialPumpState }`.

Ví dụ cURL legacy (chỉ dùng khi tự quản cookie và đã select station):

```powershell
curl.exe -sS -b seenpro.cookies.txt -X POST "$SEENPRO_BASE_URL/getconnectstate.php" `
  -H "Content-Type: application/x-www-form-urlencoded" `
  --data-urlencode "master=<master>" `
  --data-urlencode "maCot=<pumpCode>" `
  --data-urlencode "standardizedMAC=<mac>"
```

### 4.1 cURL trực tiếp toàn bộ module SeenPro

Sau login, lấy `companyAccount` từ HTML company và `stationAccount` từ HTML station:

```powershell
$companyAccount = "<COMPANY_ACCOUNT_FROM_HTML>"
$stationAccount = "<STATION_ACCOUNT_FROM_HTML>"

# Danh sách station
curl.exe -sS -c seenpro.cookies.txt -b seenpro.cookies.txt `
  --get "$SEENPRO_BASE_URL/view.php" `
  --data-urlencode "gl=3" `
  --data-urlencode "al=$companyAccount" `
  --data-urlencode "opt=v"

# Select station; response đúng là 302 Location: menu.php
curl.exe -i -c seenpro.cookies.txt -b seenpro.cookies.txt `
  --get "$SEENPRO_BASE_URL/view.php" `
  --data-urlencode "gl=2" `
  --data-urlencode "al=$stationAccount" `
  --data-urlencode "opt=v"

# Khởi tạo context station
curl.exe -sS -c seenpro.cookies.txt -b seenpro.cookies.txt "$SEENPRO_BASE_URL/menu.php"
curl.exe -sS -c seenpro.cookies.txt -b seenpro.cookies.txt "$SEENPRO_BASE_URL/quanlycuahang.php"
curl.exe -sS -c seenpro.cookies.txt -b seenpro.cookies.txt "$SEENPRO_BASE_URL/online.php"

# Các trang module
curl.exe -sS -b seenpro.cookies.txt "$SEENPRO_BASE_URL/thongtincuahang.php"
curl.exe -sS -b seenpro.cookies.txt "$SEENPRO_BASE_URL/khachhang.php"
curl.exe -sS -b seenpro.cookies.txt "$SEENPRO_BASE_URL/danhsachcotbom.php"
curl.exe -sS -b seenpro.cookies.txt "$SEENPRO_BASE_URL/khohang.php"
curl.exe -sS -b seenpro.cookies.txt "$SEENPRO_BASE_URL/quanlygia.php"

# Báo cáo doanh thu
curl.exe -sS -b seenpro.cookies.txt --get "$SEENPRO_BASE_URL/baocao.php" `
  --data-urlencode "t1=2026-10-01" `
  --data-urlencode "g1=" `
  --data-urlencode "t2=2026-10-09" `
  --data-urlencode "g2="

# Lịch sử mã bơm
curl.exe -sS -b seenpro.cookies.txt --get "$SEENPRO_BASE_URL/theodoibanhang.php" `
  --data-urlencode "t1=2026-10-01" `
  --data-urlencode "t2=2026-10-09" `
  --data-urlencode "kh=" `
  --data-urlencode "cb=" `
  --data-urlencode "nl=" `
  --data-urlencode "dkt=" `
  --data-urlencode "ts=" `
  --data-urlencode "dkl=" `
  --data-urlencode "ls=" `
  --data-urlencode "tt=" `
  --data-urlencode "sx=" `
  --data-urlencode "start=0"
```

Giá nhiên liệu (lấy `$fuelUser` và `$fuelName` từ `quanlygia.php`):

```powershell
$fuelUser = "<FUEL_USER>"
$fuelName = "<TEN_NHIEN_LIEU>"

curl.exe -sS -b seenpro.cookies.txt -X POST "$SEENPRO_BASE_URL/waittimeupdate.php" `
  -H "Content-Type: application/x-www-form-urlencoded" `
  --data-urlencode "user=$fuelUser" `
  --data-urlencode "tenNhienLieu=$fuelName"

curl.exe -sS -b seenpro.cookies.txt -X POST "$SEENPRO_BASE_URL/giaupdate.php" `
  -H "Content-Type: application/x-www-form-urlencoded" `
  --data-urlencode "user=$fuelUser" `
  --data-urlencode "tenNhienLieu=$fuelName"
```

Realtime (lấy các biến từ `online.php` và JavaScript cùng origin):

```powershell
$master = "<MASTER>"
$slave = "<SLAVE>"
$pumpCode = "<MA_COT>"
$mac = "<STANDARDIZED_MAC>"
$fuelId = "<MA_NHIEN_LIEU>"
$pumpUser = "<USER>"

curl.exe -sS -b seenpro.cookies.txt -X POST "$SEENPRO_BASE_URL/getconnectstate.php" -H "Content-Type: application/x-www-form-urlencoded" --data-urlencode "master=$master" --data-urlencode "maCot=$pumpCode" --data-urlencode "standardizedMAC=$mac"
curl.exe -sS -b seenpro.cookies.txt -X POST "$SEENPRO_BASE_URL/gettienhome.php" -H "Content-Type: application/x-www-form-urlencoded" --data-urlencode "standardizedMAC=$mac"
curl.exe -sS -b seenpro.cookies.txt -X POST "$SEENPRO_BASE_URL/getlithome.php" -H "Content-Type: application/x-www-form-urlencoded" --data-urlencode "standardizedMAC=$mac"
curl.exe -sS -b seenpro.cookies.txt -X POST "$SEENPRO_BASE_URL/getgiahome.php" -H "Content-Type: application/x-www-form-urlencoded" --data-urlencode "user=$pumpUser" --data-urlencode "maNhienLieu=$fuelId"
curl.exe -sS -b seenpro.cookies.txt -X POST "$SEENPRO_BASE_URL/gettotal.php" -H "Content-Type: application/x-www-form-urlencoded" --data-urlencode "master=$master" --data-urlencode "slave=$slave"
curl.exe -sS -b seenpro.cookies.txt -X POST "$SEENPRO_BASE_URL/getpumpstate.php" -H "Content-Type: application/x-www-form-urlencoded" --data-urlencode "standardizedMAC=$mac"
```

## 5. Response lỗi chung

API protected không có bearer hợp lệ trả HTTP `401`. Các lỗi do nguồn SeenPro thường trả:

```json
{
  "timestamp": "2026-10-09T00:00:00Z",
  "status": 503,
  "code": "DATA_PROVIDER_UNAVAILABLE",
  "message": "...",
  "path": "/api/v1/...",
  "violations": []
}
```

DTO: `ApiError(timestamp,status,code,message,path,violations[])`; violation `{ field, message }`. Code đã khai báo: `VALIDATION_FAILED` (400), `SEENPRO_SESSION_NOT_ESTABLISHED` (401), `DATA_PROVIDER_UNAVAILABLE` (503).

## 6. Lưu ý để viết prompt crawl

- Không đưa password, bearer token, cookie/PHPSESSID hay HTML chứa dữ liệu thật vào prompt.
- Luôn crawl hierarchy trước rồi mới module theo station; một backend process hiện chỉ có **một SeenPro cookie/session và một active station dùng chung**.
- Không chạy song song nhiều station trên cùng process: user A select station có thể ghi đè context của user B.
- SeenPro là nguồn read-only trong code hiện tại; không có endpoint sửa/xóa dữ liệu nghiệp vụ.
- `phone`, `email`, nhiều số liệu và timestamp có thể `null`; không tự đổi `null` thành `0`.
- Public DTO không lộ `legacyAccount`, navigation URL, credential hoặc cookie.
- Collection tham khảo có sẵn tại `docs/postman/Gas Station - SeenPro Dev.postman_collection.json`, nhưng bản hiện tại chưa lưu `accessToken` sau login và chưa gắn bearer vào các request sau; cần bổ sung trước khi chạy nguyên collection.
