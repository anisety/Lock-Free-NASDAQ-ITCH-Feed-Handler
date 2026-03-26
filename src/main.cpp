#include "itch_parser.h"
#include "spsc_ring_buffer.h"

#include <algorithm>
#include <any>
#include <cassert>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <thread>

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

static void run_unit_tests() {
    using namespace std;

    // ITCH parser A message
    array<char, ItchParser::kSizeA> a_msg{};
    a_msg[0] = 'A';
    uint64_t a_ref = 123456789;
    char side = 'B';
    uint32_t a_shares = 500;
    char stock[8] = {'T','S','L','A',' ',' ',' ',' '};
    uint32_t a_price = 25000;

    memcpy(a_msg.data()+1, &a_ref, sizeof(a_ref));
    a_msg[9] = side;
    memcpy(a_msg.data()+10, &a_shares, sizeof(a_shares));
    memcpy(a_msg.data()+14, stock, 8);
    memcpy(a_msg.data()+22, &a_price, sizeof(a_price));

    ParsedMessage parsed{};
    size_t consumed = 0;
    bool ok = ItchParser::parse(a_msg.data(), a_msg.size(), parsed, consumed);
    assert(ok);
    assert(consumed == ItchParser::kSizeA);
    assert(parsed.type == 'A');
    assert(parsed.payload.add.order_ref == a_ref);
    assert(parsed.payload.add.side == side);
    assert(parsed.payload.add.shares == a_shares);
    assert(memcmp(parsed.payload.add.stock, stock, 8) == 0);
    assert(parsed.payload.add.price == a_price);

    // ITCH parser E message
    array<char, ItchParser::kSizeE> e_msg{};
    e_msg[0] = 'E';
    uint64_t e_ref = 987654321;
    uint32_t e_shares = 250;
    uint64_t e_match = 0xCAFEBABE1234ULL;
    memcpy(e_msg.data()+1, &e_ref, sizeof(e_ref));
    memcpy(e_msg.data()+9, &e_shares, sizeof(e_shares));
    memcpy(e_msg.data()+13, &e_match, sizeof(e_match));

    ok = ItchParser::parse(e_msg.data(), e_msg.size(), parsed, consumed);
    assert(ok);
    assert(consumed == ItchParser::kSizeE);
    assert(parsed.type == 'E');
    assert(parsed.payload.exec.order_ref == e_ref);
    assert(parsed.payload.exec.executed_shares == e_shares);
    assert(parsed.payload.exec.match_number == e_match);

    // SPSC ring buffer
    SpscRingBuffer<uint64_t, 1 << 4> ring;
    for (uint64_t i = 0; i < 8; ++i) {
        bool pushed = ring.push(i);
        assert(pushed);
    }
    for (uint64_t i = 0; i < 8; ++i) {
        uint64_t out;
        bool popped = ring.pop(out);
        assert(popped);
        assert(out == i);
    }

    cout << "Unit tests passed.\n";
}

static void write_sample_file(const std::filesystem::path& path, size_t message_count) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        throw std::runtime_error("Failed to create temp file");
    }

    for (size_t i = 0; i < message_count; ++i) {
        if ((i & 1) == 0) {
            char msg[ItchParser::kSizeA];
            msg[0] = 'A';
            uint64_t ref = i + 1000;
            memcpy(msg + 1, &ref, sizeof(ref));
            msg[9] = (i % 2 == 0) ? 'B' : 'S';
            uint32_t shares = 100 + (i % 1000);
            memcpy(msg + 10, &shares, sizeof(shares));
            char stock[8] = {'N','A','S','D','A','Q',' ',' '};
            memcpy(msg + 14, stock, 8);
            uint32_t price = 10000 + (i % 1000);
            memcpy(msg + 22, &price, sizeof(price));
            out.write(msg, ItchParser::kSizeA);
        } else {
            char msg[ItchParser::kSizeE];
            msg[0] = 'E';
            uint64_t ref = i + 1000;
            memcpy(msg + 1, &ref, sizeof(ref));
            uint32_t exec = 10 + (i % 500);
            memcpy(msg + 9, &exec, sizeof(exec));
            uint64_t match = 0x100000000ULL + i;
            memcpy(msg + 13, &match, sizeof(match));
            out.write(msg, ItchParser::kSizeE);
        }
    }
}

static int run_benchmark(size_t message_count) {
    const std::filesystem::path temp_path = "/tmp/itch5_mmap_data.bin";

    write_sample_file(temp_path, message_count);

    int fd = open(temp_path.c_str(), O_RDONLY);
    if (fd < 0) {
        perror("open");
        return 1;
    }

    struct stat st;
    if (fstat(fd, &st) != 0) {
        perror("fstat");
        close(fd);
        return 1;
    }

    size_t file_size = static_cast<size_t>(st.st_size);
    void* map = mmap(nullptr, file_size, PROT_READ, MAP_PRIVATE, fd, 0);
    if (map == MAP_FAILED) {
        perror("mmap");
        close(fd);
        return 1;
    }
    close(fd);

    auto data = static_cast<const char*>(map);

    using Buffer = SpscRingBuffer<ParsedMessage, 1 << 20>;
    auto ring = std::make_unique<Buffer>();

    std::atomic<bool> done{false};
    std::atomic<size_t> consumed_count{0};

    std::thread consumer([&]() {
        ParsedMessage msg;
        while (consumed_count.load(std::memory_order_relaxed) < message_count) {
            if (ring->pop(msg)) {
                consumed_count.fetch_add(1, std::memory_order_relaxed);
            }
        }
        done.store(true, std::memory_order_release);
    });

    const auto start = std::chrono::high_resolution_clock::now();

    size_t offset = 0;
    size_t produced = 0;

    while (produced < message_count && offset < file_size) {
        ParsedMessage msg;
        size_t consumed;
        if (!ItchParser::parse(data + offset, file_size - offset, msg, consumed)) {
            std::cerr << "Parse failed at offset " << offset << "\n";
            break;
        }

        while (!ring->push(msg)) {
            std::this_thread::yield();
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

int main(int argc, char* argv[]) {
    size_t messages_count = 1'000'000;
    bool run_tests = false;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--mode=test" || arg == "--test") {
            run_tests = true;
        } else if (arg.rfind("--mode=", 0) == 0) {
            std::string mode = arg.substr(7);
            if (mode == "benchmark") {
                run_tests = false;
            } else if (mode == "test") {
                run_tests = true;
            }
        } else if (arg.rfind("--count=", 0) == 0) {
            messages_count = stoull(arg.substr(8));
        }
    }

    if (run_tests) {
        run_unit_tests();
        return 0;
    }

    return run_benchmark(messages_count);
}
