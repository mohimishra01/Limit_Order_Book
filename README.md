# Limit Order Book & Trading Engine

A multi-threaded, in-memory **limit order book and matching engine** in C++17. Traders submit buy and sell orders, the engine matches them by **price-time priority**, and every trade is **settled atomically** against cash balances and share inventories.

## Table of Contents

1. [Features](#features)
2. [Quick Start](#quick-start)
3. [Architecture](#architecture)
4. [Order Lifecycle](#order-lifecycle)
5. [Matching Engine](#matching-engine)
6. [Order Types and Time-in-Force](#order-types-and-time-in-force)
7. [Funds, Shares and Settlement](#funds-shares-and-settlement)
8. [Concurrency Model](#concurrency-model)
9. [Data Structures](#data-structures)
10. [Journal and Replay](#journal-and-replay)
11. [Built-in Simulation](#built-in-simulation)
12. [Project Structure](#project-structure)
13. [Known Limitations](#known-limitations)

---

## Features

- **Price-time priority:** best price first, FIFO within a price.
- **Limit and Market orders** with **Day, IOC and FOK** time-in-force.
- **Partial fills** across multiple resting orders and price levels.
- **O(1) average cancellation** through an order-ID lookup table.
- **Self-trade prevention** and **pre-trade risk checks** (zero quantity, invalid price, insufficient cash or shares, overflow).
- **Atomic settlement:** cash and shares for both parties move together under one lock.
- **Integer money:** all prices and balances are `int64` paise, so there is no floating-point error.
- **Producer/consumer pipeline:** many producer threads feed one matching thread.
- **Write-ahead journal and replay** to rebuild the order book.

---

## Quick Start

Requires a C++17 compiler (GCC, Clang or MSVC). No external libraries.

```bash
# Compile
g++ -std=c++17 -O2 -pthread main.cpp -o orderbook

# Run the simulation (writes journal.log, prints the final order book)
./orderbook

# Rebuild the order book from journal.log
./orderbook replay
```

On Windows (MinGW) use `orderbook.exe` and `orderbook.exe replay`. Keep all source files in the same directory.

---

## Architecture

```mermaid
flowchart LR
    subgraph P["Producers - 5 bot threads"]
        B["Trading bots<br/>OrderGenerator.h"]
    end

    B -->|"submitOrder / submitCancel"| S["Ingestion API<br/>main.cpp"]

    S -->|"1. write and flush"| J[("journal.log")]
    S -->|"2. push"| Q["orderQueue<br/>mutex + condition_variable"]

    Q -->|"pop one request"| E["engineWorker<br/>single consumer thread"]

    E --> TE["TradeEngine<br/>validate, match, settle"]
    TE <--> OB["OrderBook<br/>resting orders"]
    TE <--> UM["UserManager<br/>wallets and inventories"]

    J -.->|"replay mode"| R["replayJournal"]
    R -.-> TE
```

| File | Responsibility |
|---|---|
| `main.cpp` | Entry point. Creates users, owns the queue and journal, implements `submitOrder` / `submitCancel`, runs the threads, handles shutdown and `replay` mode. |
| `TradingAliases.h` | Type aliases (`Money`, `Price`, `Quantity`, `UserId`, `OrderId`) and the `Side`, `OrderType`, `TimeInForce` enums. |
| `OrderBook.h` | Stores resting orders by price level, with an ID lookup table and cancel support. Does not match orders. |
| `TradeEngine.h` | Validates orders, reserves assets, matches, applies time-in-force rules and self-trade prevention, and triggers settlement. |
| `UserManager.h` | Thread-safe wallets: available and locked cash and shares, plus atomic `settleTrade`. |
| `OrderGenerator.h` | Trading bots that generate limit, market, IOC, FOK, cancel and invalid orders. |

---

## Order Lifecycle

```mermaid
sequenceDiagram
    autonumber
    participant Bot as Bot thread
    participant API as submitOrder
    participant Q as orderQueue
    participant Eng as engineWorker
    participant TE as TradeEngine
    participant OB as OrderBook
    participant UM as UserManager

    Bot->>API: submitOrder(user, side, type, tif, price, qty)
    API->>API: convert Rs to paise, take next OrderId
    Note over API,Q: queueMutex held
    API->>API: append to journal.log and flush
    API->>Q: push request
    API-->>Bot: return OrderId
    API->>Eng: notify

    Eng->>Q: wait, then pop front
    Eng->>TE: processOrder
    TE->>TE: risk checks and FOK liquidity check
    TE->>UM: lock funds or shares
    loop while quantity remains and the book crosses
        TE->>OB: read best opposite order
        TE->>UM: settleTrade
        TE->>OB: reduce or remove filled order
    end
    alt Limit and Day with quantity left
        TE->>OB: rest in book
    else any other leftover
        TE->>UM: unlock unused funds or shares
    end
```

Cancel requests use the same queue, so a cancel is always processed after the order it targets.

---

## Matching Engine

### Decision flow for each order

```mermaid
flowchart TD
    A(["Order arrives"]) --> B{"Quantity is zero?"}
    B -->|yes| X1["REJECT"]
    B -->|no| C{"Limit price is zero or negative?"}
    C -->|yes| X1
    C -->|no| D{"TIF is FOK?"}
    D -->|yes| E{"Can the whole quantity fill?<br/>read-only scan"}
    E -->|no| X2["REJECT<br/>low liquidity or self-trade"]
    E -->|yes| F
    D -->|no| F{"Side?"}

    F -->|Buy| G["Limit: lock price x qty<br/>Market FOK: lock scanned cost<br/>Market Day or IOC: lock per trade"]
    F -->|Sell| H["Lock qty shares"]

    G --> I{"Reservation OK?"}
    H --> I
    I -->|no| X3["REJECT<br/>insufficient funds or shares"]
    I -->|yes| J["Matching loop"]

    J --> K{"Quantity left?"}
    K -->|no| Z(["Done"])
    K -->|yes| L{"Limit and Day,<br/>not self-trade blocked?"}
    L -->|yes| M["Rest in book<br/>and orderLookup"]
    L -->|no| N["Cancel remainder<br/>release locked funds or shares"]
    M --> Z
    N --> Z
```

### Matching loop

A buy walks the ask side from the lowest price upward. A sell walks the bid side from the highest price downward.

```mermaid
flowchart TD
    S(["Loop start"]) --> A{"Quantity left and<br/>opposite side not empty?"}
    A -->|no| Fin(["Exit loop"])
    A -->|yes| B["Take best price level<br/>and its front order"]
    B --> C{"Limit order and<br/>price does not cross?"}
    C -->|yes| Fin
    C -->|no| D{"Front order belongs<br/>to the same user?"}
    D -->|yes| E["SELF-TRADE PREVENTED<br/>stop matching"]
    E --> Fin
    D -->|no| F["tradeQty = smaller of the two quantities<br/>cost = resting price x tradeQty"]
    F --> G["Settle atomically<br/>refund if limit buyer got a better price"]
    G -->|fails| Fin
    G -->|ok| H["Update last traded price<br/>reduce quantities and level volume"]
    H --> I["Remove filled resting order<br/>erase empty price level"]
    I --> A
```

Rules as implemented:

- **Trade price is the resting order's price.**
- **Price improvement:** a limit buyer who trades below their limit gets the difference refunded from reserved cash.
- **Self-trade prevention** checks the front order at the best level. If it belongs to the incoming user, matching stops and the incoming remainder is cancelled and its reservation released.
- **Market orders never rest in the book.**

---

## Order Types and Time-in-Force

| Order | Matches immediately? | Remainder | Price |
|---|---|---|---|
| **Limit + Day** | If the price crosses | **Rests in the book** | Limit or better |
| **Limit + IOC** | If the price crosses | Cancelled | Limit or better |
| **Limit + FOK** | Only if the whole quantity can fill | Rejected up front | Limit or better |
| **Market + Day** | Yes | Cancelled (acts like IOC) | Best available |
| **Market + IOC** | Yes | Cancelled | Best available |
| **Market + FOK** | Only if the whole quantity can fill | Rejected up front | Best available |

The FOK check is a read-only scan that runs before anything is reserved. It fails if liquidity is insufficient, if the scan reaches the user's own resting order, or if a calculation would overflow.

---

## Funds, Shares and Settlement

Every order reserves assets before it can trade.

| Side | Reserved | Amount | Released |
|---|---|---|---|
| **Buy, Limit** | On acceptance | `limit price x qty` | Price-improvement refund per trade; unused remainder on cancel |
| **Buy, Market FOK** | After the FOK scan | Exact scanned cost | Fully consumed |
| **Buy, Market Day/IOC** | Per trade | `resting price x tradeQty` | Released if that trade fails to settle |
| **Sell, any** | On acceptance | `qty` shares | Unfilled remainder on cancel |

`UserManager::settleTrade` runs under a single mutex and follows "validate everything, then apply everything":

1. Sanity checks (positive cost and quantity, buyer differs from seller, both users exist, no overflow).
2. Confirm the buyer has `cost + refund` locked and the seller has `qty` locked shares.
3. Apply together: buyer's locked cash decreases and buyer receives shares; seller receives cash and loses locked shares; any refund returns to the buyer's available cash.

Settlement only moves value between accounts, so total cash and total shares stay constant.

---

## Concurrency Model

- **Many producers, one consumer.** Bot threads call `submitOrder` / `submitCancel`; a single `engineWorker` thread runs the engine.
- **Single-writer order book.** Only the matching thread touches `OrderBook` and `TradeEngine`, so the book needs no locks.
- **Atomic IDs.** `order_id_counter` is a lock-free `std::atomic`.
- **Journal and queue share one lock.** Both happen inside the same `queueMutex` section, so journal order equals queue order. This makes replay faithful.
- **No lock held while matching.** The consumer releases `queueMutex` right after popping a request.
- **Efficient waiting.** The consumer sleeps on a `condition_variable` when idle.
- **Wallet safety.** `UserManager` guards balances with its own `user_mutex`.
- **Graceful shutdown.** `main` clears `isEngineRunning` under the lock and notifies the consumer, which exits only when the queue is empty, so no queued request is dropped.

---

## Data Structures

```mermaid
classDiagram
    class OrderBook {
        bids map highest price first
        asks map lowest price first
        orderLookup map OrderId to OrderLocation
        addToWaitlist()
        findOrder()
        cancelOrder()
        printMarketDepth()
    }
    class PriceLevel {
        orders FIFO list
        totalVolume
    }
    class Order {
        id
        type
        tif
        side
        price
        quantity
        user_id
    }
    class OrderLocation {
        side
        price
        level pointer
        list iterator
    }
    class TradeEngine {
        ltp
        processOrder()
        cancelOrder()
        getLTP()
    }
    class UserManager {
        users map
        user_mutex
        addUser()
        lockFunds()
        unlockFunds()
        lockShares()
        unlockShares()
        settleTrade()
    }
    class User {
        available_funds
        locked_funds
        available_shares
        locked_shares
    }

    OrderBook "1" o-- "many" PriceLevel
    PriceLevel "1" o-- "many" Order
    OrderBook "1" o-- "many" OrderLocation
    OrderLocation ..> PriceLevel : points to
    OrderLocation ..> Order : iterator to
    UserManager "1" o-- "many" User
    TradeEngine --> OrderBook
    TradeEngine --> UserManager
```

| Structure | Purpose |
|---|---|
| `map<Price, PriceLevel, greater<>> bids` | Descending, so `begin()` is the best bid. |
| `map<Price, PriceLevel> asks` | Ascending, so `begin()` is the best ask. |
| `list<Order>` per level | FIFO time priority; O(1) erase that keeps other iterators valid. |
| `unordered_map<OrderId, OrderLocation>` | Direct jump to an order for cancel (level pointer plus list iterator). |
| `PriceLevel::totalVolume` | Aggregate quantity per price without walking the list. |

---

## Journal and Replay

Every request is appended to `journal.log` before it enters the queue, and flushed immediately. One line per request:

```
<isCancel> <orderId> <userId> <side> <type> <tif> <pricePaise> <qty>
```

| Example | Meaning |
|---|---|
| `0 1 3 1 0 0 14000 10` | New order #1, user 3: Sell, Limit, Day, Rs. 140.00, 10 shares |
| `1 3 1 0 0 0 0 0` | User 1 cancels order #3 |

Encoding: side `0` Buy, `1` Sell; type `0` Limit, `1` Market; tif `0` Day, `1` FOK, `2` IOC.

`./orderbook replay` re-creates the same four sample users, feeds every journal line to the same engine methods, and prints the rebuilt market depth. Because journal order equals queue order and the engine is single-writer, replay reproduces the same final book as the run that wrote the journal. Rejected requests are journaled too and are rejected again on replay.

---

## Built-in Simulation

A normal run starts 5 bot threads of 100 iterations each (`mt19937` seeded with `1000 + botId`), which submit **at most 500** requests (a bot skips a cancel when it has nothing to cancel).

| User ID | Name | Starting assets |
|---|---|---|
| 1 | Alice_Buyer | Rs. 2,50,000 cash |
| 2 | Bob_Buyer | Rs. 2,50,000 cash |
| 3 | Charlie_Seller | 1,000 shares |
| 4 | Diana_Seller | 1,000 shares |

Buyers and sellers are in separate pools, so this workload never triggers self-trade prevention.

| Share of requests | Action |
|---|---|
| 40% | Limit Day, passive (rests in the book) |
| 10% | Limit Day, aggressive (crosses the spread) |
| 8% / 5% | Limit IOC / Limit FOK |
| 5% / 5% / 3% | Market Day / Market IOC / Market FOK |
| 15% | Cancel the bot's oldest resting Day order |
| 5% | Risk-reject test (999,999 shares) |
| 4% | Invalid input test (price Rs. 0.00) |

Thread scheduling is not fixed, so exact trades can differ between runs. Use replay to reproduce a specific run.

---

## Project Structure

```text
.
├── main.cpp
├── TradingAliases.h
├── OrderBook.h
├── TradeEngine.h
├── UserManager.h
├── OrderGenerator.h
└── README.md
```

`journal.log` is created at runtime.

---

## Known Limitations

- **The journal is truncated on every normal run** (`journal.open("journal.log")` has no append flag) and the order-ID counter restarts at 1, so the journal describes only the latest run.
- **Replay assumes the same starting state:** the four sample users are hard-coded and not persisted.
- **Durability is best-effort:** the journal is flushed per request but never `fsync`ed.
- **No external interface:** no network API, GUI or interactive CLI; orders come from the built-in bots.
- **Not a production system:** no fees, stop orders, order amendment, multiple instruments or persisted balances.
