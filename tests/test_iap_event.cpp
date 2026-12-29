// Synthetic event peer. Exercise the worker threads and the real event framing
// without a network connection, credentials, or any user data.
#include "airplay/event_channel.h"
#include "bplist/bplist.h"
#include "crypto/hkdf.h"
#include "iap2/wire.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <memory>
#include <mutex>
#include <numeric>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {
using namespace core::airplay;
using namespace core::bplist;
using namespace std::chrono_literals;
using Bytes = std::vector<uint8_t>;

#define CHECK(expr) do { if (!(expr)) { \
    std::printf("iAP event check failed at line %d: %s\n", __LINE__, #expr); \
    std::exit(1); } } while (false)

template<class Predicate>
void waitFor(Predicate ready, std::chrono::seconds timeout = 3s) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (!ready()) {
        CHECK(std::chrono::steady_clock::now() < deadline);
        std::this_thread::sleep_for(1ms);
    }
}

struct Wire {
    std::mutex mutex;
    std::deque<Bytes> toPhone, toHost;
    std::atomic<bool> failWrite{false}, closed{false};
};

struct Stream final : core::ITcpStream {
    Wire& wire;
    explicit Stream(Wire& w) : wire(w) {}
    int read(uint8_t* out, size_t size, int) override {
        std::this_thread::sleep_for(1ms);
        std::lock_guard<std::mutex> lk(wire.mutex);
        if (wire.closed) return -1;
        if (wire.toHost.empty()) return 0;
        auto bytes = std::move(wire.toHost.front());
        wire.toHost.pop_front();
        CHECK(bytes.size() <= size);
        std::copy(bytes.begin(), bytes.end(), out);
        return int(bytes.size());
    }
    bool writeAll(const uint8_t* data, size_t size) override {
        if (wire.failWrite.exchange(false)) return false;
        std::lock_guard<std::mutex> lk(wire.mutex);
        wire.toPhone.emplace_back(data, data + size);
        return true;
    }
    void close() override { wire.closed = true; }
};

struct Listener final : core::ITcpListener {
    std::unique_ptr<core::ITcpStream> connection;
    explicit Listener(Wire& w) : connection(std::make_unique<Stream>(w)) {}
    bool start(const std::string&, uint16_t, std::string*) override { return true; }
    std::unique_ptr<core::ITcpStream> accept(int) override {
        if (!connection) std::this_thread::sleep_for(1ms);
        return std::move(connection);
    }
    uint16_t port() const override { return 0; }
    void stop() override {}
};

Bytes identification() {
    // Match the 387-byte link packet from the unfragmented v16 exchange.
    const auto tlv = core::iap2::Params().str(0, std::string(366, 'X')).encode();
    const auto payload = core::iap2::csmFrame(0x1d01, tlv);
    Bytes frame{0xff, 0x5a, 1, 0x83, 0x40, 100, 100, 10};
    frame.push_back(uint8_t(-std::accumulate(frame.begin(), frame.end(), 0)));
    frame.insert(frame.end(), payload.begin(), payload.end());
    frame.push_back(uint8_t(-std::accumulate(payload.begin(), payload.end(), 0)));
    CHECK(frame.size() == 387);
    return frame;
}

void exchange() {
    Wire wire;
    const Bytes fixture(32, 42);
    const auto read = core::crypto::hkdfSha512(fixture, "Events-Salt", "Events-Write-Encryption-Key");
    const auto write = core::crypto::hkdfSha512(fixture, "Events-Salt", "Events-Read-Encryption-Key");
    ControlCipher phone(read.data(), write.data());
    EventChannel channel(std::make_unique<Listener>(wire), fixture, 800, 600);
    waitFor([&] { return channel.controlsGeneration() != 0; });
    const auto generation = channel.controlsGeneration();
    auto receive = [&](int seq, const Bytes& expected) {
        waitFor([&] {
            std::lock_guard<std::mutex> lk(wire.mutex);
            if (wire.toPhone.empty()) return false;
            const auto& buf = wire.toPhone.front();
            phone.feed(buf.data(), buf.size());
            wire.toPhone.pop_front();
            return true;
        });
        Bytes plain;
        CHECK(phone.next(&plain));
        const std::string text(plain.begin(), plain.end());
        CHECK(text.find("POST /command RTSP/1.0\r\n") == 0);
        const auto end = text.find("\r\n\r\n");
        CHECK(end != std::string::npos);
        const auto size = plain.size() - end - 4;
        CHECK(text.find("\r\nCSeq: " + std::to_string(seq) + "\r\n") != std::string::npos);
        CHECK(text.find("\r\nContent-Length: " + std::to_string(size) + "\r\n") != std::string::npos);
        const auto body = parse(plain.data() + end + 4, size);
        if (expected.empty()) {
            CHECK(strOf(dictGet(body, "type")) == "viewAreas");
        } else {
            CHECK(strOf(dictGet(body, "type")) == "iAPSendMessage");
            CHECK(dataOf(dictGet(dictGet(body, "params"), "data")) == expected);
        }
    };
    auto respond = [&](const std::string& text) {
        const auto* bytes = reinterpret_cast<const uint8_t*>(text.data());
        std::lock_guard<std::mutex> lk(wire.mutex);
        wire.toHost.push_back(phone.encrypt(bytes, text.size()));
    };

    const Bytes detect{0xff, 0x55, 2, 0, 0xee, 16};
    const auto id = identification();
    const auto view = dict({{"type", str("viewAreas")}});
    CHECK(channel.sendIapMessage(detect, generation));
    CHECK(channel.sendCommand(view, generation, true));
    CHECK(channel.sendIapMessage(id, generation));
    receive(1, detect);
    receive(2, {});
    receive(3, id);
    CHECK(channel.viewAreaReply(generation) == 0);

    // Two iAP replies arrive in reverse order. The view-area reply at the
    // end serves as a barrier for the reader thread processing the batch.
    respond("RTSP/1.0 404 Missing\r\nCSeq: 999\r\n\r\n"
            "RTSP/1.0 400 Bad\r\nCSeq: 3junk\r\n\r\n"
            "RTSP/1.0 100 Continue\r\nCSeq: 3\r\n\r\n"
            "RTSP/1.0 500 Error\r\nCSeq: 3\r\nContent-Length: 12\r\n\r\nprivate-body"
            "RTSP/1.0 200 Duplicate\r\nCSeq: 3\r\n\r\n"
            "RTSP/1.0 200 OK\r\nCSeq: 1\r\n\r\n"
            "RTSP/1.0 200 OK\r\nCSeq: 2\r\n\r\n");
    waitFor([&] { return channel.viewAreaReply(generation) != 0; });
    CHECK(channel.viewAreaReply(generation) == 1);
    CHECK(channel.sendCommand(view, generation, true));
    receive(4, {});
    respond("RTSP/1.0 400 Bad\r\nCSeq: 4\r\n\r\n");
    waitFor([&] { return channel.viewAreaReply(generation) != 0; });
    CHECK(channel.viewAreaReply(generation) == -1);

    // Successful enqueue must not be reported as a successful socket write.
    wire.failWrite = true;
    CHECK(channel.sendIapMessage(id, generation));
    waitFor([&] { return !wire.failWrite; });
    wire.closed = true;
    waitFor([&] { return !channel.controlsGeneration(); });
    CHECK(!channel.sendIapMessage(id, generation));
    channel.stop();
}

void checkTrace(FILE* log) {
    std::rewind(log);
    std::vector<std::string> lines;
    char buf[2048];
    while (std::fgets(buf, sizeof buf, log)) {
        std::string line(buf);
        CHECK(line.find("private-") == std::string::npos);
        CHECK(line.find("XXXXXXXX") == std::string::npos);
        CHECK(line.find("5858585858585858") == std::string::npos);
        if (line.find("[iAP2]") != std::string::npos)
            lines.push_back(" " + line.substr(0, line.find('\n')) + " ");
    }
    auto count = [&](std::string phase, std::string seq = {}, std::string field = {}) {
        return std::count_if(lines.begin(), lines.end(), [&](const auto& line) {
            return line.find(" event=" + phase + " ") != std::string::npos &&
                   (seq.empty() || line.find(" cseq=" + seq + " ") != std::string::npos) &&
                   (field.empty() || line.find(" " + field + " ") != std::string::npos);
        });
    };
    CHECK(count("queued") == 3);
    CHECK(count("write") == 3);
    CHECK(count("write", "1", "ok=1") == 1);
    CHECK(count("write", "3", "ok=1") == 1);
    CHECK(count("write", "5", "ok=0") == 1);
    CHECK(count("reply") == 2);
    CHECK(count("reply", "3", "status=500") == 1);
    CHECK(count("reply", "1", "status=200") == 1);
}
} // namespace

int main() {
    FILE* log = std::tmpfile();
    const int saved = dup(STDERR_FILENO);
    CHECK(log && saved >= 0 && dup2(fileno(log), STDERR_FILENO) >= 0);
    exchange();
    std::fflush(stderr);
    CHECK(dup2(saved, STDERR_FILENO) >= 0);
    close(saved);
    checkTrace(log);
    std::fclose(log);
    std::puts("iAP event writes, CSeq replies, view areas and disconnect passed");
}
