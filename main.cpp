#include "OrderBook.h"
#include "UserManager.h"
#include "TradeEngine.h"
#include <thread>
#include <queue>
#include <mutex>
#include <condition_variable>

using namespace std;

// Structure to hold raw order requests in the waiting queue
struct OrderRequest {
    UserId u_id;
    Side side;
    OrderType type;
    Price price;
    Quantity qty;
};

// --- PRODUCER-CONSUMER QUEUE SETUP ---
queue<OrderRequest> orderQueue;
mutex queueMutex;              // Protects the queue from concurrent access crashes
condition_variable cv;         // Wakes up the engine thread when a new order arrives
bool isEngineRunning = true;

// 1. PRODUCER: Accepts orders from users/network instantly
void submitOrder(UserId u_id, Side side, OrderType type, Price price, Quantity qty) {
    {
        lock_guard<mutex> lock(queueMutex);
        orderQueue.push({u_id, side, type, price, qty});
    }
    cv.notify_one(); // Signal the background engine that an order is ready
}

// 2. CONSUMER: Background thread running the TradeEngine continuously
void engineWorker(TradeEngine& engine) {
    while (true) {
        OrderRequest req;
        {
            unique_lock<mutex> lock(queueMutex);
            // Sleep until queue has orders OR system shuts down (saves CPU)
            cv.wait(lock, [] { return !orderQueue.empty() || !isEngineRunning; });

            if (!isEngineRunning && orderQueue.empty()) break;

            req = orderQueue.front();
            orderQueue.pop();
        }
        // Process order outside the queue lock so new orders can still enter the queue
        engine.processOrder(req.u_id, req.side, req.type, req.price, req.qty);
    }
}

int main() {
    OrderBook book;
    UserManager userMgr;
    TradeEngine engine(book, userMgr);

    // Step 1: Register Users with Initial Balances
    UserId amit = userMgr.addUser("Amit", 50000.0);
    UserId rahul = userMgr.addUser("Rahul", 50000.0);
    UserId kabir = userMgr.addUser("Kabir", 15000.0); // Kabir only has Rs. 15,000

    // Step 2: Start the Matching Engine on a separate background thread
    thread matchingThread(engineWorker, ref(engine));

    // Step 3: Simulate Fast Incoming Orders
    submitOrder(amit, Side::Sell, OrderType::Limit, 122.00, 100);
    submitOrder(rahul, Side::Sell, OrderType::Limit, 123.00, 200);

    // Step 4: OVERBOOKING TEST
    // Kabir tries to place two simultaneous Buy orders worth Rs. 12,000 each (Total: 24,000)
    // Since he only has Rs. 15,000, the 1st will lock Rs. 12,000, and the 2nd will be REJECTED!
    submitOrder(kabir, Side::Buy, OrderType::Limit, 120.00, 100); // Costs Rs. 12,000 (Accepted)
    submitOrder(kabir, Side::Buy, OrderType::Limit, 120.00, 100); // Costs Rs. 12,000 (Rejected!)

    // Step 5: Graceful Shutdown
    this_thread::sleep_for(chrono::milliseconds(100)); // Let background thread finish processing
    {
        lock_guard<mutex> lock(queueMutex);
        isEngineRunning = false;
    }
    cv.notify_all();
    matchingThread.join(); // Wait for engine thread to close safely

    book.printMarketDepth(engine.getLTP());

    return 0;
}