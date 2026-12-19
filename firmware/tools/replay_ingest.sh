#!/usr/bin/env bash
# Gửi lại đúng byte firmware SEENGATE gửi (format string sao từ poller.cpp / uploader.cpp / seengate.ino).
# SỬA FORMAT TRONG FIRMWARE THÌ SỬA CẢ FILE NÀY.
#
# Giao dịch:
#   replay_ingest.sh <host> <port> <apiKey> <stationCode> <dispenser> <seq> <fuel> <price> <volume> <amount> <finished|null>
# Body tuỳ ý (mô phỏng file hỏng trên SD):
#   RAW_BODY='{hong' replay_ingest.sh <host> <port> <apiKey> <stationCode>
# Heartbeat:
#   HEARTBEAT=1 BAD=2 QUEUED=5 replay_ingest.sh <host> <port> <apiKey> <stationCode>
# Biên bản đối soát (fw_logic.cpp buildReconJson):
#   RECON=1 replay_ingest.sh <host> <port> <apiKey> <stationCode> <dispenser> <windowIndex> <status> <totalStart> <totalEnd> <meterMl> <recordedMl> <diffMl> <sales>
#   (status: OK | MISSING | EXCESS | DOWNTIME_GAP | RESET; AFTER_REBOOT=true / FORCED=true để bật cờ)
host=$1 port=$2 key=$3 code=$4
path=/api/v1/ingest/transaction
if [ -n "${HEARTBEAT:-}" ]; then
  path=/api/v1/ingest/heartbeat
  # seengate.ino buildHeartbeat()
  body=$(printf '{"stationId":"%s","fw":"0.5.0","uptimeS":%lu,"queued":%lu,"bad":%lu,"movedToBad":%lu,"reconOk":%lu,"reconMismatch":%lu,"reconPending":%lu,"unsettled":%lu,"pumpsOnline":%u,"pumpsTotal":%u,"rtcOk":%s,"lastHttp":%d}' \
    "$code" 3600 "${QUEUED:-0}" "${BAD:-0}" "${BAD:-0}" 12 0 0 0 4 4 true "${LAST_HTTP:-200}")
  txid=-
elif [ -n "${RECON:-}" ]; then
  path=/api/v1/ingest/reconciliation
  disp=$5 win=$6 st=$7 t0=$8 t1=$9 meter=${10} rec=${11} diff=${12} sales=${13}
  txid=$(printf '%s-%02u-W%lu' "$code" "$disp" "$win")
  # fw_logic.cpp buildReconJson()
  body=$(printf '{"stationId":"%s","dispenser":"%02u","reconId":"%s","windowIndex":%lu,"status":"%s","totalStart":%lu,"totalEnd":%lu,"totalDecimals":%u,"meterMl":%lu,"recordedMl":%lu,"diffMl":%ld,"sales":%u,"counterDelta":%s,"afterReboot":%s,"forced":%s,"from":%s,"to":%s}' \
    "$code" "$disp" "$txid" "$win" "$st" "$t0" "$t1" 2 "$meter" "$rec" "$diff" "$sales" null "${AFTER_REBOOT:-false}" "${FORCED:-false}" '"2026-12-05T08:00:00+07:00"' '"2026-12-05T08:15:00+07:00"')
elif [ -n "${RAW_BODY+x}" ]; then
  body=$RAW_BODY
  txid=-
else
  disp=$5 seq=$6 fuel=$7 price=$8 vol=$9 amount=${10} fin=${11}
  txid=$(printf '%s-%02u-%lu' "$code" "$disp" "$seq")
  [ "$fin" = null ] && finj=null || finj="\"$fin\""
  # poller.cpp commit()
  body=$(printf '{"stationId":"%s","dispenser":"%02u","pumpCode":"%lu","deviceTxId":"%s","fuelType":"%s","unitPrice":%lu,"volume":%s,"amount":%lu,"finishedAt":%s}' \
    "$code" "$disp" "$seq" "$txid" "$fuel" "$price" "$vol" "$amount" "$finj")
fi
# uploader.cpp start()
header=$(printf 'POST %s HTTP/1.1\r\nHost: %s:%u\r\nX-Station-Id: %s\r\nX-Api-Key: %s\r\nContent-Type: application/json\r\nContent-Length: %u\r\nConnection: close\r\n\r\n' \
  "$path" "$host" "$port" "$code" "$key" "$(printf '%s' "$body" | wc -c)"; printf x); header=${header%x}
exec 3<>/dev/tcp/$host/$port
printf '%s' "$header" >&3          # write #1
printf '%s' "$body" >&3            # write #2
IFS= read -r -t 3 status <&3       # firmware chỉ đọc dòng trạng thái
exec 3<&- 3>&-
code_=$(echo "$status" | tr -d '\r' | awk '{print $2}')
echo "HTTP ${code_:-0}  hdr=${#header}B body=$(printf '%s' "$body" | wc -c)B  txid=$txid"
