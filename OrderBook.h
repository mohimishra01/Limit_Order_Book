#pragma once
#include <iostream>
#include <map>
#include <list>
#include <string>
#include <iomanip>

using namespace std;


//  ALIASES 
using Price = double;
using Quantity = uint32_t;
using OrderId = uint64_t;


//  ENUM CLASSES 
enum class Side { Buy, Sell };
enum class OrderType { Limit, Market };


// CORE  order STRUCTURE
struct Order {
    OrderId id;
    OrderType type;
    Side side;
    Price price;
    Quantity quantity;
    UserId user_id;
};

struct PriceLevel {
    list<Order> orders;
    Quantity totalVolume = 0;
};


//--DATABASE CLASS--
class OrderBook {
public:
    map<Price, PriceLevel, greater<Price>> bids_; // buy orders
    map<Price, PriceLevel> asks_;    // sell orders              
    OrderId nextOrderId_ = 1;                     


    // waitlist/queue creating function
    void addToWaitlist(Order order) {
        if (order.side == Side::Buy) {
            bids_[order.price].orders.push_back(order);
            bids_[order.price].totalVolume += order.quantity;
        } else {
            asks_[order.price].orders.push_back(order);
            asks_[order.price].totalVolume += order.quantity;
        }
    }

    void printMarketDepth(double currentLTP = 0.0) {
        const string RESET = "\033[0m";
        const string BOLD = "\033[1m";
        const string GREEN = "\033[32m";
        const string RED = "\033[31m";
        const string BG_GREEN = "\033[42;37m";
        const string BG_RED = "\033[41;37m";

        double bestBid = bids_.empty() ? 0.0 : bids_.begin()->first;
        double bestAsk = asks_.empty() ? 0.0 : asks_.begin()->first;
        double spread = (bestBid > 0 && bestAsk > 0) ? (bestAsk - bestBid) : 0.0;

        // 1. Top Header
        cout << "\n" << BOLD << "Order BOOK " << RESET 
             << setw(35) << "BEST BID" << setw(10) << "BEST ASK" << setw(10) << "SPREAD" << setw(10) << "LTP" << "\n";
        
        cout << setw(50) << BOLD << fixed << setprecision(2) << bestBid 
             << setw(10) << bestAsk 
             << setw(10) << spread 
             << setw(10) << currentLTP << RESET << "\n\n";

        // 2. Super Headers
        cout << "-------------------------------------------------------\n";
        cout << BG_GREEN << BOLD << setw(18) << "BUY (BIDS)" << setw(9) << "" << RESET;
        cout << "|";
        cout << BG_RED << BOLD << setw(19) << "SELL (ASKS)" << setw(9) << "" << RESET << "\n";
        cout << "-------------------------------------------------------\n";

        // 3. Sub Headers (Changed to PERSONS)
        cout << setw(8) << "PERSONS" << setw(8) << "QTY" << setw(10) << "PRICE  " << "|" 
             << setw(10) << "  PERSONS" << setw(8) << "QTY" << setw(8) << "PRICE" << "\n";
        cout << "-------------------------------------------------------\n";

        // 4. Data Iteration
        auto bidIt = bids_.begin();
        auto askIt = asks_.begin();
        Quantity totalBuyQty = 0, totalSellQty = 0;

        while (bidIt != bids_.end() || askIt != asks_.end()) {
            
            // --- BUY SIDE ---
            if (bidIt != bids_.end()) {
                // Number of persons is exactly the size of the list at this price
                int personsCount = bidIt->second.orders.size(); 
                Quantity qty = bidIt->second.totalVolume;
                Price price = bidIt->first;
                
                cout << setw(8) << personsCount << setw(8) << qty;
                cout << GREEN << BOLD << setw(10) << fixed << setprecision(2) << price << " " << RESET;
                
                totalBuyQty += qty;
                bidIt++;
            } else {
                cout << setw(8) << "-" << setw(8) << "-" << setw(11) << "- ";
            }

            cout << "|";

           // --- SELL SIDE ---
            if (askIt != asks_.end()) {
                Price price = askIt->first;
                Quantity qty = askIt->second.totalVolume;
                // Number of persons is exactly the size of the list at this price
                int personsCount = askIt->second.orders.size(); 
                
                // Naya Order: Pehle PERSONS, fir QTY, aur end mein PRICE
                cout << " " << setw(7) << personsCount << setw(8) << qty;
                cout << RED << BOLD << " " << setw(9) << fixed << setprecision(2) << price << RESET;
                
                totalSellQty += qty;
                askIt++;
            } else {
                // Khali jagah ke '-' ko bhi naye column design ke hisaab se align kiya hai
                cout << " " << setw(7) << "-" << setw(8) << "-" << setw(10) << "-";
            }
            cout << "\n";
        }

        // 5. Total Row
        cout << "-------------------------------------------------------\n";
        cout << BOLD << setw(8) << "TOTAL" << setw(8) << totalBuyQty << setw(10) << "" << " |" 
             << setw(10) << "" << setw(8) << totalSellQty << setw(8) << "TOTAL" << RESET << "\n";
        cout << "-------------------------------------------------------\n";
    }
};
