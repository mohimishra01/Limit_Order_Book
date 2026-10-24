#pragma once
#include <iostream>
#include <map>
#include <unordered_map>
#include <iterator>
#include <list>
#include <iomanip> //(Input/Output Manipulators) is a C++ header used to format how numbers and text are printed on the terminal.
#include "TradingAliases.h"

using namespace std;

// orderbook:-serve as In-Memory Database

// Core Order Structure
struct Order {
    OrderId id;
    OrderType type;
    TimeInForce tif = TimeInForce::Day; // NEW: Default time-in-force is Day 
    Side side;
    Price price;       // Stored in integer paise (e.g., Rs. 120.50 = 12050 paise)
    Quantity quantity; // no. of shares either for buy or sell depends on ordertype
    UserId user_id;    // Owner of the order
};


// Represents all resting orders at a specific price point (FIFO queue)
struct PriceLevel {
    list<Order> orders;
    Quantity totalVolume = 0;
};


// Remembers WHERE a resting order sits, so it can be found and removed without searching
struct OrderLocation {
    Side side;                    // Buy -> bids, Sell -> asks
    Price price;                  // which price level
    PriceLevel* level;            // pointer to that level (map nodes never move)
    list<Order>::iterator it;     // the order's own position inside the level's list
};



// In-Memory Order Book
class OrderBook {
private:
    // Helper: Converts integer paise to decimal Rupees for display
    double toRupees(Price paise) const {
        return static_cast<double>(paise) / 100.0;
    }

public:
    // Price Priority: Bids sorted Highest-First, Asks sorted Lowest-First
    map<Price, PriceLevel, greater<Price>> bids; // Buy orders
    map<Price, PriceLevel> asks;                 // Sell orders
    
    // order ID -> where it sits (for O(1) cancel)
    unordered_map<OrderId, OrderLocation> orderLookup;
    
    // Adds an unfulfilled Limit order to the resting waitlist and also fillup orderlookup table
    void addToWaitlist(const Order& order) {
        PriceLevel & level = (order.side == Side::Buy) ? bids[order.price] : asks[order.price];
        level.orders.push_back(order);
        level.totalVolume += order.quantity;
        auto it=prev(level.orders.end());
        
        //filling up oderlookup map
        orderLookup[order.id] = {order.side, order.price, &level, it};
    }

    // Look up a resting order by ID (nullptr if it is not resting in the book)
    const Order* findOrder(OrderId id) const {
        auto it = orderLookup.find(id);
        if (it == orderLookup.end()) return nullptr;
        return &(*it->second.it);
    }

    // Remove a resting order by ID. Gives the removed order back so the caller can release its funds/shares.
    bool cancelOrder(OrderId id, Order& removed) {
        auto it = orderLookup.find(id);
        if (it == orderLookup.end()) return false;

        OrderLocation loc = it->second;
        removed = *loc.it;

        loc.level->totalVolume -= loc.it->quantity;
        loc.level->orders.erase(loc.it);

        // if that was the last order at this price, remove the empty level
        if (loc.level->orders.empty()) {
            if (loc.side == Side::Buy) bids.erase(loc.price);
            else asks.erase(loc.price);
        }

        orderLookup.erase(it);
        return true;
    }

    // Simple, clean terminal table for Order Book state
    void printMarketDepth(Price currentLTP = 0) const {
        cout << fixed << setprecision(2);                                               //iomanip
        
        cout << "\n=== ORDER BOOK (LTP: ";
        if (currentLTP == 0) cout << "no trades yet";
        else cout << "Rs. " << toRupees(currentLTP);
            cout << ") ===\n";
            cout << "--- SELL (ASKS) ---\n";
        
        if (asks.empty()) {
            cout << "  [Empty]\n";
        } 
        else {
            for (const auto& entry : asks) {
                Price price = entry.first;
                const PriceLevel& level = entry.second;
                cout << "  Price: Rs. " << toRupees(price)
                     << " | Qty: " << level.totalVolume
                     << " | Orders: " << level.orders.size() << "\n";
            }
        }

        cout << "--- BUY (BIDS) ---\n";
        if (bids.empty()) {
            cout << "  [Empty]\n";
        } else {
            for (const auto& entry : bids) {
                Price price = entry.first;
                const PriceLevel& level = entry.second;
                cout << "  Price: Rs. " << toRupees(price)
                     << " | Qty: " << level.totalVolume
                     << " | Orders: " << level.orders.size() << "\n";
            }
        }
        cout << "=====================================\n";
    }
};