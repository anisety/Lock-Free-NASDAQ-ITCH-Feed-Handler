#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

struct AddOrder {
    uint64_t order_ref;
    char side;
    uint32_t shares;
    char stock[8];
    uint32_t price;
};

struct OrderExecuted {
    uint64_t order_ref;
    uint32_t executed_shares;
    uint64_t match_number;
};

struct ParsedMessage {
    char type;
    union {
        AddOrder add;
        OrderExecuted exec;
    } payload;
};

class ItchParser {
public:
    static constexpr size_t kSizeA = 1 + 8 + 1 + 4 + 8 + 4;
    static constexpr size_t kSizeE = 1 + 8 + 4 + 8;

    static bool parse(const char* ptr, size_t avail, ParsedMessage& out, size_t& consumed) {
        if (avail < 1) return false;
        const char t = ptr[0];
        if (t == 'A') {
            if (avail < kSizeA) return false;
            out.type = 'A';
            const char* p = ptr + 1;
            std::memcpy(&out.payload.add.order_ref, p, sizeof(uint64_t));
            p += 8;
            out.payload.add.side = *p++;
            std::memcpy(&out.payload.add.shares, p, sizeof(uint32_t));
            p += 4;
            std::memcpy(out.payload.add.stock, p, 8);
            p += 8;
            std::memcpy(&out.payload.add.price, p, sizeof(uint32_t));
            p += 4;
            consumed = kSizeA;
            return true;
        }
        if (t == 'E') {
            if (avail < kSizeE) return false;
            out.type = 'E';
            const char* p = ptr + 1;
            std::memcpy(&out.payload.exec.order_ref, p, sizeof(uint64_t));
            p += 8;
            std::memcpy(&out.payload.exec.executed_shares, p, sizeof(uint32_t));
            p += 4;
            std::memcpy(&out.payload.exec.match_number, p, sizeof(uint64_t));
            p += 8;
            consumed = kSizeE;
            return true;
        }
        return false;
    }
};

template <typename T, size_t Capacity>
class SpscRingBuffer {
    static_assert((Capacity & (Capacity - 1)) == 0, "Capacity must be power of two");

public:
    SpscRingBuffer() noexcept = default;

    bool push(const T& item) noexcept {
        const size_t head = write_index_.load(std::memory_order_relaxed);
        const size_t next_head = (head + 1) & mask_;
        const size_t tail = read_index_.load(std::memory_order_acquire);
        if (next_head == tail) {
            return false;
        }
        buffer_[head] = item;
        write_index_.store(next_head, std::memory_order_release);
        return true;
    }

    bool pop(T& item) noexcept {
        const size_t tail = read_index_.load(std::memory_order_relaxed);
        const size_t head = write_index_.load(std::memory_order_acquire);
        if (tail == head) {
            return false;
        }
        item = buffer_[tail];
        read_index_.store((tail + 1) & mask_, std::memory_order_release);
        return true;
    }

private:
    static constexpr size_t mask_ = Capacity - 1;
    alignas(64) std::atomic<size_t> write_index_{0};
    alignas(64) std::atomic<size_t> read_index_{0};
    T buffer_[Capacity];
};

int main() {
    constexpr size_t messages_count = 1'000'000;
    const std::filesystem::path temp_path = "/tmp/itch5_mmap_data.bin";

    {
        std::ofstream out(temp_path, std::ios::binary | std::ios::trunc);
        if (!out) {
            std::cerr << "Failed to create temp file.\n";
            return 1;
        }
        out.seekp(0, std::ios::beg);

        for (size_t i = 0; i < messages_count; ++i) {
            if ((i & 1) == 0) {
                char msg[ItchParser::kSizeA];
                msg[0] = 'A';
                uint64_t ref = i + 1000;
                std::memcpy(msg + 1, &ref, sizeof(ref));
                msg[9] = (i % 2 == 0) ? 'B' : 'S';
                uint32_t shares = 100 + (i % 1000);
                std::memcpy(msg + 10, &shares, sizeof(shares));
                char stock[8] = {'N','A','S','D','A','Q',' ',' '};
                std::memcpy(msg + 14, stock, 8);
                uint32_t price = 10000 + (i % 1000);
                std::memcpy(msg + 22, &price, sizeof(price));
                out.write(msg, ItchParser::kSizeA);
            } else {
                char msg[ItchParser::kSizeE];
                msg[0] = 'E';
                uint64_t ref = i + 1000;
                std::memcpy(msg + 1, &ref, sizeof(ref));
                uint32_t exec = 10 + (i % 500);
                std::memcpy(msg + 9, &exec, sizeof(exec));
                uint64_t match = 0x100000000 + i;
                std::memcpy(msg + 13, &match, sizeof(match));
                out.write(msg, ItchParser::kSizeE);
            }
        }
        out.close();
    }

    int fd = open(temp_path.c_str(), O_RDONLY);
    if (fd < 0) {
        std::perror("open");
        return 1;
    }

    struct stat st;
    if (fstat(fd, &st) != 0) {
        std::perror("fstat");
        close(fd);
        return 1;
    }

    size_t file_size = static_cast<size_t>(st.st_size);
    void* map = mmap(nullptr, file_size, PROT_READ, MAP_PRIVATE, fd, 0);
    if (map == MAP_FAILED) {
        std::perror("mmap");
        close(fd);
        return 1;
    }

    close(fd);

    auto data = static_cast<const char*>(map);

    using Buffer = SpscRingBuffer<ParsedMessage, 1 << 20>;
    Buffer ring;

    std::atomic<bool> done{false};
    std::atomic<size_t> consumed_count{0};

    std::thread consumer([&]() {
        ParsedMessage msg;
        while (consumed_count.load(std::memory_order_relaxed) < messages_count) {
            if (ring.pop(msg)) {
                consumed_count.fetch_add(1, std::memory_order_relaxed);
            }
        }
        done.store(true, std::memory_order_release);
    });

    const auto start = std::chrono::high_resolution_clock::now();

    size_t offset = 0;
    size_t produced = 0;

    while (produced < messages_count && offset < file_size) {
        ParsedMessage msg;
        size_t consumed;
        if (!ItchParser::parse(data + offset, file_size - offset, msg, consumed)) {
            std::cerr << "Parse failed at offset " << offset << "\n";
            break;
        }

        while (!ring.push(msg)) {
            // spin
        }

        offset += consumed;
        produced++;
    }

    while (!done.load(std::memory_order_acquire)) {
        std::this_thread::yield();
    }

    const auto end = std::chrono::high_resolution_clock::now();
    const auto elapsed_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(end - start).count();

    munmap(map, file_size);

    const double avg_ns = static_cast<double>(elapsed_ns) / static_cast<double>(consumed_count.load());

    std::cout << "Total messages processed: " << consumed_count << "\n";
    std::cout << "Elapsed: " << elapsed_ns << " ns\n";
    std::cout << "Avg per message: " << avg_ns << " ns\n";

    consumer.join();
    return 0;
}
