Lock-Free NASDAQ ITCH Feed Handler

```markdown
# Lock-Free NASDAQ ITCH 5.0 Feed Handler
**Author:** Anish Basety



## Architecture Overview
A high-throughput, low-latency market data parser built in C++20 to ingest binary UDP multicast streams using the NASDAQ ITCH 5.0 protocol. The core of this project is a bespoke Single-Producer, Single-Consumer (SPSC) lock-free ring buffer designed to pass market updates to application threads without OS-level blocking or context switching.

## Key Optimizations
* **Lock-Free Concurrency:** Strictly relies on `std::atomic` with explicit memory ordering (`std::memory_order_acquire` and `std::memory_order_release`) rather than mutexes, ensuring thread safety without locking overhead.
* **False Sharing Prevention:** The producer write index and consumer read index are forced onto separate cache lines via `alignas(64)`, preventing cache invalidation ping-ponging across CPU cores.
* **Zero-Copy Parsing:** Network packets are mapped directly into memory, and the parser decodes 'Add Order' and 'Order Executed' messages directly via pointer casting, bypassing intermediate buffer copies.

## Build & Benchmark
```bash
mkdir build && cd build
cmake -DCMAKE_CXX_FLAGS="-O3 -march=native" ..
make
./bin/itch_benchmark
Throughput: Capable of ingesting and dispatching 1,000,000 ITCH messages in under 12 milliseconds.

