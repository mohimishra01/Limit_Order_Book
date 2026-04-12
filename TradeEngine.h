#pragma once
#include "OrderBook.h"

class TradeEngine {
private:
    OrderBook& book_; // Engine database ko reference (link) kar raha hai
    double ltp_ = 0.0; // Last Traded Price

public:
    // Constructor
    TradeEngine(OrderBook& book) : book_(book) {}

    double getLTP() { return ltp_; }

    // Yeh function har naye order par call hoga!
    void processOrder(Side side, OrderType type, Price limitPrice, Quantity qty, string name) {
        // Step 1: Naya order banao
        Order newOrder = {book_.nextOrderId_++, type, side, limitPrice, qty, name};
        
        cout << "\n>>> [NEW ORDER] " << name << " wants to " 
             << (side == Side::Buy ? "BUY " : "SELL ") << qty << " shares";
        if(type == OrderType::Limit) cout << " at max price " << limitPrice << "\n";
        else cout << " at MARKET price!\n";

        // Step 2: Buy Side ki Matching Logic
        if (side == Side::Buy) {
            // Jab tak quantity bachi hai aur sellers (asks) market mein hain
            while (newOrder.quantity > 0 && !book_.asks_.empty()) {
                auto bestAsk = book_.asks_.begin();
                Price sellerPrice = bestAsk->first;

                // Agar Limit order hai aur seller mehenga hai, toh RUK JAO!
                if (newOrder.type == OrderType::Limit && newOrder.price < sellerPrice) {
                    break; 
                }

                // Agar yahan aaye, matlab overlap mil gaya (Sauda hoga!)
                list<Order>& sellerList = bestAsk->second.orders;
                Order& topSeller = sellerList.front();

                // Kitne shares ka sauda hoga? (Jo dono mein se kam ho)
                Quantity tradeQty = min(newOrder.quantity, topSeller.quantity);

                // --- TRADE EXECUTION ---
                ltp_ = sellerPrice; // Naya LTP update hua!
                cout << "\033[1;32m[TRADE EXECUTED] " << tradeQty << " shares @ Rs." 
                     << ltp_ << " (" << newOrder.personName << " bought from " 
                     << topSeller.personName << ")\033[0m\n";

                // Quantities kam karo
                newOrder.quantity -= tradeQty;
                topSeller.quantity -= tradeQty;
                bestAsk->second.totalVolume -= tradeQty;

                // Agar seller ka maal khatam, usko line se nikalo
                if (topSeller.quantity == 0) {
                    sellerList.pop_front();
                }
                // Agar is daam par saare sellers khatam, price level hi delete kardo
                if (sellerList.empty()) {
                    book_.asks_.erase(bestAsk);
                }
            }
        } 
        // Step 3: Sell Side ki Matching Logic (Buy ka ekdum ulta)
        else {
             while (newOrder.quantity > 0 && !book_.bids_.empty()) {
                auto bestBid = book_.bids_.begin();
                Price buyerPrice = bestBid->first;

                // Limit order aur buyer sasta maang raha hai, toh RUK JAO!
                if (newOrder.type == OrderType::Limit && newOrder.price > buyerPrice) {
                    break;
                }

                list<Order>& buyerList = bestBid->second.orders;
                Order& topBuyer = buyerList.front();

                Quantity tradeQty = min(newOrder.quantity, topBuyer.quantity);

                // --- TRADE EXECUTION ---
                ltp_ = buyerPrice;
                cout << "\033[1;31m[TRADE EXECUTED] " << tradeQty << " shares @ Rs." 
                     << ltp_ << " (" << newOrder.personName << " sold to " 
                     << topBuyer.personName << ")\033[0m\n";

                newOrder.quantity -= tradeQty;
                topBuyer.quantity -= tradeQty;
                bestBid->second.totalVolume -= tradeQty;

                if (topBuyer.quantity == 0) buyerList.pop_front();
                if (buyerList.empty()) book_.bids_.erase(bestBid);
            }
        }

        // Step 4: Bach gaya order? Waitlist mein dalo (Agar Limit order hai)
        if (newOrder.quantity > 0) {
            if (newOrder.type == OrderType::Limit) {
                book_.addToWaitlist(newOrder);
                cout << "[WAITLIST] " << newOrder.personName << "'s remaining " 
                     << newOrder.quantity << " shares added to book.\n";
            } else {
                cout << "[CANCELLED] Market order for " << newOrder.personName 
                     << ". Remaining " << newOrder.quantity << " shares cancelled (No liquidity).\n";
            }
        }
    }
};