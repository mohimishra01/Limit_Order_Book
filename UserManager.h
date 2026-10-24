#pragma once
#include <iostream>
#include <string>
#include <unordered_map>
#include <cstdint>
#include <limits>
#include <mutex>
#include <stdexcept>
#include "TradingAliases.h"

using namespace std;

// Represents a single trader's wallet and share inventory
struct User {
    UserId user_id;
    string name;
    
    // Cash in paise (for Buy orders)
    Money available_funds = 0; // Free cash ready for new orders
    Money locked_funds = 0;    // Cash reserved for resting/active Buy orders
    
    // Share inventory (for Sell orders)
    Quantity available_shares = 0; // Free shares ready to sell
    Quantity locked_shares = 0;    // Shares reserved for resting/active Sell orders
};

class UserManager {
private:
    unordered_map<UserId, User> users; // O(1) lookup table for users (no trailing underscore)
    mutex user_mutex;                  // Protects all user balances from race conditions
    UserId next_user_id = 1;           // Auto-incrementing ID generator

public:
    // 1. Register a new user with initial cash (in paise) and initial shares
    UserId addUser(string name, Money initial_balance, Quantity initial_shares = 0) {
        if (initial_balance < 0) {
            throw invalid_argument("Initial balance cannot be negative");
        }

        lock_guard<mutex> lock(user_mutex); // Lock before modifying the map
        
        UserId new_id = next_user_id++;
        users[new_id] = {new_id, name, initial_balance, 0, initial_shares, 0};
        
        return new_id; 
    }

    // 2. Reserve cash before a Buy order enters the engine
    bool lockFunds(UserId user_id, Money amount) { 
        lock_guard<mutex> lock(user_mutex);
        
        if (amount <= 0) return false;

        auto it = users.find(user_id);
        if (it == users.end()) return false;
        
        User& user = it->second;

        // Check if user has enough free cash
        if (user.available_funds < amount) return false;

        // Guard against integer overflow BEFORE adding to locked_funds
        if (user.locked_funds > numeric_limits<Money>::max() - amount) {
            return false;
        }

        // Safe to update state
        user.available_funds -= amount;
        user.locked_funds += amount;
        return true;
    }

    // 3. Release reserved cash (on order cancel or price improvement refund)
    bool unlockFunds(UserId user_id, Money amount) {
        lock_guard<mutex> lock(user_mutex);

        if (amount <= 0) return false;

        auto it = users.find(user_id);
        if (it == users.end()) return false;

        User& user = it->second;

        // Never release more cash than what is currently locked
        if (user.locked_funds < amount) return false;

        // Guard against integer overflow BEFORE adding back to available_funds
        if (user.available_funds > numeric_limits<Money>::max() - amount) {
            return false;
        }

        user.locked_funds -= amount;
        user.available_funds += amount;
        return true;
    }

    
    // 6. Reserve shares before a Sell order enters the engine
    bool lockShares(UserId user_id, Quantity quantity) {
        lock_guard<mutex> lock(user_mutex);

        if (quantity == 0) return false;

        auto it = users.find(user_id);
        if (it == users.end()) return false;

        User& user = it->second;

        if (user.available_shares < quantity) return false;

        if (user.locked_shares > numeric_limits<Quantity>::max() - quantity) {
            return false;
        }

        user.available_shares -= quantity;
        user.locked_shares += quantity;
        return true;
    }

    // 4. Release reserved shares when a Sell order is cancelled
    bool unlockShares(UserId user_id, Quantity quantity) {
        lock_guard<mutex> lock(user_mutex);

        if (quantity == 0) return false;

        auto it = users.find(user_id);
        if (it == users.end()) return false;

        User& user = it->second;

        if (user.locked_shares < quantity) return false;

        if (user.available_shares > numeric_limits<Quantity>::max() - quantity) {
            return false;
        }

        user.locked_shares -= quantity;
        user.available_shares += quantity;
        return true;
    }


    // 5. Settle ONE trade atomically: all steps happen under a single lock, or nothing happens.
    bool settleTrade(UserId buyer, UserId seller, Money cost, Quantity qty, Money refund) {
        lock_guard<mutex> lock(user_mutex);

        // --- basic sanity ---
        if (cost <= 0 || qty == 0 || refund < 0) return false;
        if (buyer == seller) return false;
        if (refund > numeric_limits<Money>::max() - cost) return false;

        auto bIt = users.find(buyer);
        auto sIt = users.find(seller);
        if (bIt == users.end() || sIt == users.end()) return false;
        User& b = bIt->second;
        User& s = sIt->second;

        // --- validate EVERYTHING before changing ANYTHING ---
        if (b.locked_funds < cost + refund) return false;
        if (s.locked_shares < qty) return false;
        if (s.available_funds > numeric_limits<Money>::max() - cost) return false;
        if (b.available_funds > numeric_limits<Money>::max() - refund) return false;
        if (b.available_shares > numeric_limits<Quantity>::max() - qty) return false;

        // --- apply all changes (cannot fail from here on) ---
        b.locked_funds     -= cost;      // buyer pays from reserved cash
        s.available_funds  += cost;      // seller receives cash
        s.locked_shares    -= qty;       // seller gives reserved shares
        b.available_shares += qty;       // buyer receives shares
        
        if (refund > 0) {                // price improvement: unused reserved cash goes back
            b.locked_funds    -= refund;
            b.available_funds += refund;
        }
        return true;
    }
};