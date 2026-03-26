#include "itch_parser.h"
#include <cstring>

bool ItchParser::parse(const char* ptr, size_t avail, ParsedMessage& out, size_t& consumed) {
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
