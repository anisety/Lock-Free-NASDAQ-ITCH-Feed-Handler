#pragma once

#include <cstddef>
#include <cstdint>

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

    static bool parse(const char* ptr, size_t avail, ParsedMessage& out, size_t& consumed);
};
