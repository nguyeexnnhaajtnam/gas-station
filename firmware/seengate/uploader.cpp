#include "uploader.h"
#include <Ethernet.h>
#include "config.h"
#include "txqueue.h"
#include "log.h"

#define HEARTBEAT_PATH "/api/v1/ingest/heartbeat"
#define RECON_PATH     "/api/v1/ingest/reconciliation"

namespace {
enum class State : uint8_t { Idle, Waiting };
enum class Job : uint8_t { Heartbeat, Main, Recon, Bad };

EthernetClient client;
State state = State::Idle;
Job job = Job::Main;
char body[448];   // = poller json[]
char statusLine[16];
uint8_t statusLen = 0;
uint32_t startedAt = 0;
uint32_t nextAttemptAt = 0;     // backoff chung (mạng/server lỗi)
uint32_t nextHeartbeatAt = 0;   // 0 -> gửi ngay khi có mạng sau boot
uint32_t nextBadAt = 0;
uint32_t nextReconAt = 0;
uint32_t backoff = 0;
uint8_t rejects = 0;            // 4xx liên tiếp cho giao dịch đầu /Q
int lastStatus_ = -1;
uint32_t sent_ = 0;
uint32_t movedToBad_ = 0;
uploader::HeartbeatBuilder buildHeartbeat = nullptr;

bool due(uint32_t at) { return (int32_t)(millis() - at) >= 0; }
// Phân loại mã HTTP ở fw_logic (test trên máy tính).
bool isSuccess(int s) { return classifyHttpStatus(s) == HttpOutcome::Success; }
bool isAuth(int s) { return classifyHttpStatus(s) == HttpOutcome::AuthFailed; }
bool isReject(int s) { return classifyHttpStatus(s) == HttpOutcome::Rejected; }

void networkFailure(int status) {
  backoff = backoff == 0 ? UPLOAD_BACKOFF_MIN_MS : min(backoff * 2, UPLOAD_BACKOFF_MAX_MS);
  LOGF("upload: loi %d, thu lai sau %lus", status, (unsigned long)(backoff / 1000));
  nextAttemptAt = millis() + backoff;
}

void finishHeartbeat(int status) {
  nextHeartbeatAt = millis() + (isSuccess(status) ? HEARTBEAT_MS : HEARTBEAT_RETRY_MS);
  if (isAuth(status)) LOGF("heartbeat: %d - sai stationCode/apiKey trong DEVICE.TXT?", status);
  else if (!isSuccess(status) && !isReject(status)) networkFailure(status);
}

void finishMain(int status) {
  if (isSuccess(status)) {
    txq::main.pop();
    sent_++;
    rejects = 0;
    return;                                        // gửi tiếp ngay món sau
  }
  if (isAuth(status)) {
    LOGF("upload: %d - sai stationCode/apiKey trong DEVICE.TXT?", status);
    nextAttemptAt = millis() + UPLOAD_AUTH_RETRY_MS;
    return;
  }
  if (isReject(status)) {
    if (++rejects < UPLOAD_MAX_REJECTS) {
      LOGF("upload: bi tu choi %d (lan %u/%u)", status, rejects, UPLOAD_MAX_REJECTS);
      networkFailure(status);
      return;
    }
    rejects = 0;
    if (txq::moveHeadToBad(body)) {
      movedToBad_++;
      LOGF("!!! upload: tu choi %d x%u -> chuyen sang /BAD (con %lu). KHONG xoa, se thu lai moi %lu phut",
           status, UPLOAD_MAX_REJECTS, (unsigned long)txq::bad.pending(), BAD_RETRY_MS / 60000UL);
    } else {
      LOGF("!!! upload: khong ghi duoc /BAD (SD?) - giu o /Q");
      networkFailure(status);
    }
    return;
  }
  networkFailure(status);
}

void finishBad(int status) {
  if (isSuccess(status)) {
    txq::bad.pop();
    sent_++;
    LOGF("upload: 1 giao dich /BAD da gui duoc (con %lu)", (unsigned long)txq::bad.pending());
    nextBadAt = millis();                          // server nhận lại được -> xả tiếp
    return;
  }
  txq::bad.rotate(body);                           // lần sau thử giao dịch khác, không kẹt một món
  nextBadAt = millis() + BAD_RETRY_MS;
  if (!isReject(status) && !isAuth(status)) networkFailure(status);
}

// Biên bản đối soát: không phải giao dịch, nhưng là CẢNH BÁO -> không bao giờ xoá khi chưa 2xx.
// Server cũ chưa có endpoint (404) -> xoay vòng, thử lại chậm; giao dịch ở /Q không bị chặn vì /Q đi trước.
void finishRecon(int status) {
  if (isSuccess(status)) {
    txq::recon.pop();
    nextReconAt = millis();
    return;
  }
  txq::recon.rotate(body);
  nextReconAt = millis() + (isReject(status) || isAuth(status) ? BAD_RETRY_MS : UPLOAD_BACKOFF_MAX_MS);
  if (!isReject(status) && !isAuth(status)) networkFailure(status);
}

void finish(int status) {
  client.stop();
  state = State::Idle;
  lastStatus_ = status;
  if (isSuccess(status)) backoff = 0;
  switch (job) {
    case Job::Heartbeat: finishHeartbeat(status); break;
    case Job::Main:      finishMain(status); break;
    case Job::Recon:     finishRecon(status); break;
    case Job::Bad:       finishBad(status); break;
  }
}

bool start(Job j) {
  job = j;
  client.setConnectionTimeout(UPLOAD_CONNECT_TIMEOUT_MS);
  if (!client.connect(g_config.host, g_config.port)) return false;
  char path[32];
  strcpy_P(path, j == Job::Heartbeat ? PSTR(HEARTBEAT_PATH) : j == Job::Recon ? PSTR(RECON_PATH) : PSTR(INGEST_PATH));
  char header[340];   // xấu nhất: path 24 + host 47 + station 16 + apiKey 63 + phần cố định ~165
  size_t n = buildRequestHeader(header, sizeof header, path, g_config.host, g_config.port,
                                g_config.stationCode, g_config.apiKey, strlen(body));
  if (n == 0) { client.stop(); return false; }
  client.write((const uint8_t*)header, n);    // 2 lần write -> 2 gói TCP, không phải hàng chục gói nhỏ
  client.write((const uint8_t*)body, strlen(body));
  statusLen = 0;
  startedAt = millis();
  state = State::Waiting;
  return true;
}

void startOrFail(Job j) {
  if (!start(j)) finish(0);
}

// "HTTP/1.1 200 " -> 200 (Tomcat không gửi reason phrase)
int parseStatus() {
  statusLine[statusLen] = 0;
  return parseHttpStatus(statusLine);
}
}  // namespace

namespace uploader {

void begin(HeartbeatBuilder builder) {
  buildHeartbeat = builder;
  state = State::Idle;
  nextAttemptAt = nextHeartbeatAt = nextBadAt = nextReconAt = millis();
}

void tick(bool networkReady) {
  if (state == State::Idle) {
    if (!networkReady || !due(nextAttemptAt)) return;
    if (buildHeartbeat && due(nextHeartbeatAt)) {
      if (buildHeartbeat(body, sizeof body) > 0) { startOrFail(Job::Heartbeat); return; }
      nextHeartbeatAt = millis() + HEARTBEAT_MS;
    }
    if (txq::main.peek(body, sizeof body)) { startOrFail(Job::Main); return; }
    if (due(nextReconAt) && txq::recon.peek(body, sizeof body)) { startOrFail(Job::Recon); return; }
    if (due(nextBadAt) && txq::bad.peek(body, sizeof body)) { startOrFail(Job::Bad); return; }
    return;
  }
  // Waiting: chỉ cần dòng trạng thái
  while (client.available()) {
    char c = (char)client.read();
    if (c == '\n' || statusLen >= sizeof statusLine - 1) { finish(parseStatus()); return; }
    if (c != '\r') statusLine[statusLen++] = c;
  }
  if (!client.connected()) { finish(statusLen ? parseStatus() : 0); return; }
  if (millis() - startedAt > UPLOAD_RESPONSE_TIMEOUT_MS) finish(0);
}

void retryBadNow() { nextBadAt = millis(); nextAttemptAt = millis(); }
int lastStatus() { return lastStatus_; }
uint32_t sentCount() { return sent_; }
uint32_t movedToBadCount() { return movedToBad_; }

}  // namespace uploader
