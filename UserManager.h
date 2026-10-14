#pragma once
#include <iostream>
#include <string>
#include <unordered_map>
#include <mutex>

using namespace std;

using UserId = uint64_t; // Alias banaya taaki code clean aur readable dikhe

struct User {
    UserId user_id;
    string name;
    double available_funds; // Jo paisa free pada hai
    double locked_funds;    // Jo paisa kisi resting/pending order ke liye rok liya gaya hai (Margin Hold)
};

class UserManager {
private:
    unordered_map<UserId, User> users_; // O(1) time mein user search karne ke liye hash map
    mutex user_mutex_;                  // Yeh humara 'Taala' (Lock) hai jo thread safety dega
    UserId next_user_id_ = 1;           // Auto-increment hone wala ID

public:
    // 1. System mein naya user add karna
    UserId addUser(string name, double initial_balance) {
        // LOCK: Jaise hi thread yahan aayega, taala lag jayega.
        // Agar 2 threads ek hi nanosecond mein user add kar rahe hain, toh ek ko wait karna padega.
        lock_guard<mutex> lock(user_mutex_); 
        
        UserId new_id = next_user_id_++;
        users_[new_id] = {new_id, name, initial_balance, 0.0};
        
        return new_id; 
        // UNLOCK: Function return hote hi lock_guard apne aap taala khol dega (RAII concept).
    }

    // 2. PRE-TRADE RISK CHECK (Overbooking rokne ka main logic)
    bool lockFunds(UserId user_id, double amount) { 
        // LOCK: Balance check karne se pehle data lock karo taaki read/write clash na ho
        lock_guard<mutex> lock(user_mutex_);
        
        // Check 1: User map mein exist karta hai?
        // Check 2: Kya uske paas utna 'available' paisa hai?
        if (users_.find(user_id) != users_.end() && users_[user_id].available_funds >= amount) {
            // Paisa available se nikaal kar locked (margin) mein daal do
            users_[user_id].available_funds -= amount;
            users_[user_id].locked_funds += amount;
            return true; // Order aage engine mein process hone do
        }
        
        cout << "[REJECTED] User ID " << user_id << " has insufficient funds for Rs." << amount << "\n";
        return false; // Paise nahi hain, order yahi turant cancel kar do
    }

    // 3. TRADE EXECUTED: Permanently deduct the spent amount from locked funds
    void commitTrade(UserId user_id, double amount) {
        lock_guard<mutex> lock(user_mutex_);
        if (users_.find(user_id) != users_.end()) {
            users_[user_id].locked_funds -= amount;
        }
    }
    
    // 4. ORDER CANCELLED: Move the locked margin back to available funds
    void unlockFunds(UserId user_id, double amount) {
        lock_guard<mutex> lock(user_mutex_);
        if (users_.find(user_id) != users_.end()) {
            users_[user_id].locked_funds -= amount;
            users_[user_id].available_funds += amount;
        }
    }
};