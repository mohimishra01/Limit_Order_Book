#include "OrderBook.h"
#include "UserManager.h"
#include "TradeEngine.h"
#include "TradingAliases.h"
#include "OrderGenerator.h"
#include <cmath>
#include <thread>
#include <queue>
#include <mutex>
#include <condition_variable>
#include <atomic> // NEW: For hardware-level thread-safe counting

using namespace std;

// Structure to hold raw order requests in the waiting queue
struct OrderRequest {
    OrderId orderId;        // NEW: ID assigned before entering queue
    UserId u_id;
    Side side;
    OrderType type;
    TimeInForce tif;
    Price price;
    Quantity qty;
    bool isCancel = false;    // Flag to tell the engine about cancelling request
};

// --- global ---
queue<OrderRequest> orderQueue;    // shared data
mutex queueMutex;                 // Protects the queue from concurrent access crashes
condition_variable cv;           // Wakes up the engine thread when a new order arrives
bool isEngineRunning = true;

// lock-free counter for Order IDs. 
atomic<OrderId> order_id_counter{1};


// CALLED BY INGESTION THREAD FUNCTION (PRODUCER) THROUGH runTradingBot: Pushes cancel request to the ORDER queue
void submitCancel(UserId u_id, OrderId target_order_id) {
    {
        lock_guard<mutex> lock(queueMutex);
        OrderRequest req{};
        req.isCancel = true;
        req.u_id = u_id;
        req.orderId = target_order_id;
        orderQueue.push(req);
    }
    cv.notify_one(); 
}


//  CALLED BY INGESTION THREAD FUNCTION (PRODUCER) THROUGH runTradingBot: Accepts orders and pushes them to the queue
OrderId submitOrder(UserId u_id, Side side, OrderType type, TimeInForce tif, double priceInRupees, Quantity qty) {
    Price priceInPaise = std::llround(priceInRupees * 100.0); // Rupees -> Paise conversion
    
    // Hardware-level atomic increment (instant, no software locks needed)
    OrderId order_id = order_id_counter.fetch_add(1);

    {
        lock_guard<mutex> lock(queueMutex); // lock_guard is fine here because we don't need manual unlocking
        orderQueue.push({order_id, u_id, side, type, tif, priceInPaise, qty});
    }
    cv.notify_one(); // Wake up the processing thread

    return order_id;
}

// 1.INGESTION THREAD FUNCTION (PRODUCER): THAT RUNDS ORDER GENERATOR SCRIPT
void ingestionWorker(const vector<UserId>& buyerPool, const vector<UserId>& sellerPool) {
    // Option A: run the random generator (5 bot threads inside)
    runOrderGenerator(buyerPool, sellerPool);

    // Option B: send your own hand-written orders instead
    // submitOrder(users[1], Side::Sell, OrderType::Market, TimeInForce::IOC, 0, 5);
    // submitCancel(users[0], id);
}

// 2. CONSUMER thread function (CONSUMER):  running the TradeEngine continuously
void engineWorker(TradeEngine& engine) {
    while (true) {
        OrderRequest req;
        {
            // unique_lock is MANDATORY here because cv.wait() needs to unlock/relock dynamically
            unique_lock<mutex> lock(queueMutex);
            
            // Sleep until queue has orders OR system shuts down (saves 100% CPU usage)
            cv.wait(lock, [] { return !orderQueue.empty() || !isEngineRunning; });

            if (!isEngineRunning && orderQueue.empty()) break;

            req = orderQueue.front();
            orderQueue.pop();
        } // Lock is automatically released here so ingestion thread can push new orders concurrently!



        // EVENT ROUTER: Single-Writer Principle
        if (req.isCancel) {
            engine.cancelOrder(req.u_id, req.orderId);
        } 
        else{
            engine.processOrder(req.orderId, req.u_id, req.side, req.type, req.tif, req.price, req.qty);
        }
    }
}


int main() {
    OrderBook book;
    UserManager userMgr;
    TradeEngine engine(book, userMgr);

    
    // 1. Create Separated User Pools to Completely Prevent Self-Trades
    // Buyers get cash, Sellers get initial share inventory
    vector<UserId> buyerPool = {
        userMgr.addUser("Alice_Buyer", 25000000, 0),   // Rs. 2,50,000 cash
        userMgr.addUser("Bob_Buyer",   25000000, 0)    // Rs. 2,50,000 cash
    };

    vector<UserId> sellerPool = {
        userMgr.addUser("Charlie_Seller", 0, 1000),    // 1,000 shares inventory
        userMgr.addUser("Diana_Seller",   0, 1000)     // 1,000 shares inventory
    };


//-------------THREADS---------------------------

    // INGESTION THREAD (PRODUCER)          ---cref is constrant reference wrapper and avoid passing copy
    thread ingestionThread(ingestionWorker, cref(buyerPool), cref(sellerPool));   // starts pushing orders
    
    //PROCESS THREAD (CONSUMER)
    thread matchingThread(engineWorker, ref(engine));
    

    // wait until all orders are pushed
    ingestionThread.join();

    
    
    // Step 2: Graceful Shutdown
    this_thread::sleep_for(chrono::milliseconds(100)); // Let background thread finish processing
    {
        lock_guard<mutex> lock(queueMutex);
        isEngineRunning = false;
    }
    cv.notify_all();
    matchingThread.join(); // Wait for engine thread to close safely
    
    // Print Final Order Book State
    book.printMarketDepth(engine.getLTP());

    return 0;
}