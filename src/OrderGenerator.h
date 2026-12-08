#pragma once
#include <vector>
#include <random>
#include <thread>
#include "TradingAliases.h"

using namespace std;

OrderId submitOrder(UserId u_id, Side side, OrderType type, TimeInForce tif, double priceInRupees, Quantity qty);
void submitCancel(UserId u_id, OrderId target_order_id);

struct SavedOrder {
    UserId u_id;
    OrderId order_id;
};

inline void runTradingBot(int botId, const vector<UserId>& buyerPool, const vector<UserId>& sellerPool, int ordersPerBot) {
    mt19937 rng(1000 + botId);

    uniform_int_distribution<size_t> buyerDist(0, buyerPool.size() - 1);
    uniform_int_distribution<size_t> sellerDist(0, sellerPool.size() - 1);
    uniform_int_distribution<int> sideDist(0, 1);       
    uniform_int_distribution<int> rollDist(0, 99);      
    
    // NEW: Broad price range distributions to create rich, multi-level market depth!
    uniform_int_distribution<int> passiveBuyPrice(100, 115);   // Bids below mid-market (Rs. 100 - 115)
    uniform_int_distribution<int> aggressiveBuyPrice(116, 125);// Bids crossing spread (Rs. 116 - 125)
    uniform_int_distribution<int> aggressiveSellPrice(116, 125);// Asks crossing spread (Rs. 116 - 125)
    uniform_int_distribution<int> passiveSellPrice(126, 140);  // Asks above mid-market (Rs. 126 - 140)
    uniform_int_distribution<int> normalPriceDist(115, 125);   // IOC/FOK general spread
    
    uniform_int_distribution<Quantity> qtyDist(1, 15);   

    vector<SavedOrder> restingCandidates;

    for (int i = 0; i < ordersPerBot; ++i) {
        Side side = (sideDist(rng) == 0) ? Side::Buy : Side::Sell;
        UserId u_id = (side == Side::Buy) ? buyerPool[buyerDist(rng)] : sellerPool[sellerDist(rng)];

        int roll = rollDist(rng);

        // 1. Cancel (15%)
        if (roll >= 76 && roll <= 90) {
            if (!restingCandidates.empty()) {
                SavedOrder target = restingCandidates.front();
                restingCandidates.erase(restingCandidates.begin());
                submitCancel(target.u_id, target.order_id);
            }
            continue; 
        }

        // 2. RMS Rejects (5%)
        if (roll >= 91 && roll <= 95) {
            submitOrder(u_id, side, OrderType::Limit, TimeInForce::Day, 120.00, 999999);
            continue;
        }

        // 3. Invalid Input (4%)
        if (roll >= 96) {
            submitOrder(u_id, side, OrderType::Limit, TimeInForce::Day, 0.00, 10); 
            continue;
        }

        OrderType type;
        TimeInForce tif;
        double price = 0.0;
        Quantity qty = qtyDist(rng);

        if (roll < 40) {
            // Limit Day, passive (40%) -> Spread across a wide range so they rest at multiple levels
            type = OrderType::Limit; 
            tif = TimeInForce::Day;
            price = static_cast<double>((side == Side::Buy) ? passiveBuyPrice(rng) : passiveSellPrice(rng));
        } 
        else if (roll < 50) {
            // Limit Day, aggressive (10%) -> Crosses spread to execute
            type = OrderType::Limit; 
            tif = TimeInForce::Day;
            price = static_cast<double>((side == Side::Buy) ? aggressiveBuyPrice(rng) : aggressiveSellPrice(rng));
        } 
        else if (roll < 58) {
            type = OrderType::Limit; tif = TimeInForce::IOC;
            price = static_cast<double>(normalPriceDist(rng));
        } 
        else if (roll < 63) {
            type = OrderType::Limit; tif = TimeInForce::FOK;
            price = static_cast<double>(normalPriceDist(rng));
        } 
        else if (roll < 68) {
            type = OrderType::Market; tif = TimeInForce::Day;
            price = 0.00; 
        } 
        else if (roll < 73) {
            type = OrderType::Market; tif = TimeInForce::IOC;
            price = 0.00;
        } 
        else {
            type = OrderType::Market; tif = TimeInForce::FOK;
            price = 0.00;
        }

        OrderId id = submitOrder(u_id, side, type, tif, price, qty);

        if (type == OrderType::Limit && tif == TimeInForce::Day) {
            restingCandidates.push_back({u_id, id});
        }
    }
}

inline void runOrderGenerator(const vector<UserId>& buyerPool, const vector<UserId>& sellerPool) {
    const int NUM_THREADS = 5;
    const int ORDERS_PER_THREAD = 100;
    vector<thread> botThreads;

    for (int i = 0; i < NUM_THREADS; ++i) {
        botThreads.emplace_back(runTradingBot, i, cref(buyerPool), cref(sellerPool), ORDERS_PER_THREAD);
    }

    for (thread& bot : botThreads) {
        bot.join();
    }
}