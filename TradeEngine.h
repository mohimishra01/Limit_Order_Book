#pragma once
#include "OrderBook.h"
#include "UserManager.h" // NEW: User balance aur mutex locks ke liye

class TradeEngine {
private:
    OrderBook& book_;       // OrderBook database ka reference
    UserManager& user_mgr_; // Bank/Wallet manager ka reference
    double ltp_ = 0.0;      // Last Traded Price

public:
    // Constructor: Book aur UserManager dono ko engine se link kar diya
    TradeEngine(OrderBook& book, UserManager& user_mgr) 
        : book_(book), user_mgr_(user_mgr) {}

    double getLTP() { return ltp_; }

    // Har naye order par yeh function call hoga
    void processOrder(UserId u_id, Side side, OrderType type, Price limitPrice, Quantity qty) {
        
        // --- STEP 0: PRE-TRADE RISK CHECK (Overbooking Prevention) ---
        // Agar Buy Limit order hai, toh order book mein jane se pehle paisa lock karo
        if (side == Side::Buy && type == OrderType::Limit) {
            double required_funds = limitPrice * qty;
            if (!user_mgr_.lockFunds(u_id, required_funds)) {
                return; // Insufficient funds! Order yahin se reject ho gaya.
            }
        }

        // --- STEP 1: CREATE NEW ORDER ---
        Order newOrder = {book_.nextOrderId_++, type, side, limitPrice, qty, u_id};
        
        cout << "\n>>> [NEW ORDER] User " << u_id << " wants to " 
             << (side == Side::Buy ? "BUY " : "SELL ") << qty << " shares";
        if (type == OrderType::Limit) cout << " at max price " << limitPrice << "\n";
        else cout << " at MARKET price!\n";

        // --- STEP 2: BUY SIDE MATCHING LOGIC ---
        if (side == Side::Buy) {
            while (newOrder.quantity > 0 && !book_.asks_.empty()) {
                auto bestAsk = book_.asks_.begin();
                Price sellerPrice = bestAsk->first; // Sabse sasta seller price

                // Limit Check: Agar seller buyer ke limit price se mehenga hai, toh ruk jao
                if (newOrder.type == OrderType::Limit && newOrder.price < sellerPrice) {
                    break; 
                }

                list<Order>& sellerList = bestAsk->second.orders;
                Order& topSeller = sellerList.front(); // FIFO: Jo seller pehle aaya
                Quantity tradeQty = min(newOrder.quantity, topSeller.quantity);
                double tradeCost = tradeQty * sellerPrice;

                // Market Buy Risk Check: Market order mein paisa pehle lock nahi hua tha, toh abhi check karo
                if (newOrder.type == OrderType::Market) {
                    if (!user_mgr_.lockFunds(u_id, tradeCost)) {
                        cout << "[CANCELLED] Market Buy failed for User " << u_id << " (Insufficient funds).\n";
                        newOrder.quantity = 0; // Order aage process mat karo
                        break;
                    }
                }

                // --- TRADE EXECUTION ---
                ltp_ = sellerPrice;
                cout << "\033[1;32m[TRADE EXECUTED] " << tradeQty << " shares @ Rs." 
                     << ltp_ << " (User " << newOrder.user_id << " bought from User " 
                     << topSeller.user_id << ")\033[0m\n";

                // Funds Settlement: Locked funds se actual trade cost kaat lo
                user_mgr_.commitTrade(newOrder.user_id, tradeCost);

                // Price Improvement: Agar saste mein sauda hua, toh bacha hua locked paisa wapas unlock karo
                if (newOrder.type == OrderType::Limit && newOrder.price > sellerPrice) {
                    double saved_funds = (newOrder.price - sellerPrice) * tradeQty;
                    user_mgr_.unlockFunds(newOrder.user_id, saved_funds);
                }

                // Quantities update karo
                newOrder.quantity -= tradeQty;
                topSeller.quantity -= tradeQty;
                bestAsk->second.totalVolume -= tradeQty;

                // Memory Cleanup: Order ya price level khatam ho gaya toh delete karo
                if (topSeller.quantity == 0) sellerList.pop_front();
                if (sellerList.empty()) book_.asks_.erase(bestAsk);
            }
        } 
        // --- STEP 3: SELL SIDE MATCHING LOGIC ---
        else {
            while (newOrder.quantity > 0 && !book_.bids_.empty()) {
                auto bestBid = book_.bids_.begin();
                Price buyerPrice = bestBid->first; // Sabse mehenga buyer price

                // Limit Check: Agar buyer seller ke limit price se sasta maang raha hai, toh ruk jao
                if (newOrder.type == OrderType::Limit && newOrder.price > buyerPrice) {
                    break;
                }

                list<Order>& buyerList = bestBid->second.orders;
                Order& topBuyer = buyerList.front();
                Quantity tradeQty = min(newOrder.quantity, topBuyer.quantity);
                double tradeCost = tradeQty * buyerPrice;

                // --- TRADE EXECUTION ---
                ltp_ = buyerPrice;
                cout << "\033[1;31m[TRADE EXECUTED] " << tradeQty << " shares @ Rs." 
                     << ltp_ << " (User " << newOrder.user_id << " sold to User " 
                     << topBuyer.user_id << ")\033[0m\n";

                // Buyer ka paisa (jo waitlist mein aate waqt lock hua tha) ab permanently kaat lo
                user_mgr_.commitTrade(topBuyer.user_id, tradeCost);

                newOrder.quantity -= tradeQty;
                topBuyer.quantity -= tradeQty;
                bestBid->second.totalVolume -= tradeQty;

                if (topBuyer.quantity == 0) buyerList.pop_front();
                if (buyerList.empty()) book_.bids_.erase(bestBid);
            }
        }

        // --- STEP 4: HANDLE REMAINING QUANTITY ---
        if (newOrder.quantity > 0) {
            if (newOrder.type == OrderType::Limit) {
                // Limit order hai toh waitlist mein daal do (Paisa already locked hai Step 0 mein)
                book_.addToWaitlist(newOrder);
                cout << "[WAITLIST] User " << newOrder.user_id << "'s remaining " 
                     << newOrder.quantity << " shares added to book.\n";
            } else {
                // Market order hai aur liquidity khatam ho gayi, toh cancel kardo
                cout << "[CANCELLED] Market order for User " << newOrder.user_id 
                     << ". Remaining " << newOrder.quantity << " shares cancelled (No liquidity).\n";
            }
        }
    }
};