#pragma once
#include <iostream>
#include <limits>
#include <iomanip>
#include <algorithm>
#include "TradingAliases.h"
#include "OrderBook.h"
#include "UserManager.h"

using namespace std;

class TradeEngine {
private:
    OrderBook& book;       // OrderBook database ka reference
    UserManager& user_mgr; // Bank/Wallet manager ka reference
    Price ltp = 0;      // Last Traded Price
    
     // Helper: Converts paise to Rupees for clean console output
    double toRupees(Price paise) const {
        return static_cast<double>(paise) / 100.0;
    }

    // Safe multiplication (Price * Quantity) to prevent 64-bit integer overflow (Roadmap 3.4)
    bool calculateNotional(Price price, Quantity quantity, Money& result) const {
        if (price <= 0 || quantity == 0) {
            return false;
        }
        if (quantity > static_cast<Quantity>(numeric_limits<Money>::max() / price)) {
            return false;
        }
        result = price * static_cast<Money>(quantity);
        return true;
    }
    // Checks if an FOK order can be 100% filled right now (Read-Only)
    bool canFillCompletely(UserId u_id, Side side, OrderType type, Price limitPrice, Quantity qty, Money& totalCost) const {
        Quantity remaining = qty;
        totalCost = 0;

        if (side == Side::Buy) {
            // Look at SELLERS (asks), cheapest first
            for (auto const& level : book.asks) {
                Price askPrice = level.first;
                //market orders are break proof since they don't have limtprice
                if (type == OrderType::Limit && askPrice > limitPrice) break; // Seller too expensive

                for (auto const& order : level.second.orders) {
                    if (order.user_id == u_id) return false; // Self-trade prevention

                    Quantity take = min(remaining, order.quantity);
                    Money cost = 0;
                
                    // Calculate cost and prevent overflow
                    if (!calculateNotional(askPrice, take, cost)) return false;
                    if (totalCost > numeric_limits<Money>::max() - cost) return false; 

                    totalCost += cost;
                    remaining -= take;

                    if (remaining == 0) return true; // Got all shares!
                }
            }
        } 
        else {
            // Look at BUYERS (bids), highest first
            for (auto const& level : book.bids) {
                Price bidPrice = level.first;

                //market orders are break proof since they don't have limtprice
                if (type == OrderType::Limit && bidPrice < limitPrice) break; // Buyer too cheap

                for (auto const& order : level.second.orders) {
                    if (order.user_id == u_id) return false; // Self-trade prevention

                    Quantity take = min(remaining, order.quantity);
                    remaining -= take;

                    if (remaining == 0) return true; // Got all shares!
                }
            }
        }
        
        return false; // Not enough shares found
    }

   
public:
    
    // it cancels order resting in orderbook
    void cancelOrder(UserId u_id, OrderId order_id) {
        const Order* found = book.findOrder(order_id);
        if (found == nullptr) {
            cout << "[CANCEL REJECTED] Order #" << order_id << " not found (already filled or cancelled).\n";
            return;
        }
        if (found->user_id != u_id) {
            cout << "[CANCEL REJECTED] Order #" << order_id << " does not belong to User " << u_id << ".\n";
            return;
        }

        Order removed{};
        if (!book.cancelOrder(order_id, removed)) return;

        // Give back whatever was still reserved for the remaining quantity
        if (removed.side == Side::Buy) {
            Money unspent = 0;
            if (calculateNotional(removed.price, removed.quantity, unspent)) {
                user_mgr.unlockFunds(removed.user_id, unspent);
            }
        } else {
            user_mgr.unlockShares(removed.user_id, removed.quantity);
        }

        cout << "[CANCELLED] User " << u_id << "'s order #" << order_id
             << " (" << removed.quantity << " shares) cancelled by user.\n";
    }
    
    
    // Constructor: Book aur UserManager dono ko engine se link kar diya
    TradeEngine(OrderBook& bookRef, UserManager& userMgrRef) 
        : book(bookRef), user_mgr(userMgrRef) {}

    Price getLTP() const { return ltp; }

    // Main entry point for every incoming order
    void processOrder(OrderId order_id, UserId u_id, Side side, OrderType type, TimeInForce tif, Price limitPrice, Quantity qty) {
        
        // --- STEP 0: Risk Manager system :"Fail-Fast / Early Exit" ---
        if (qty == 0) {
            cout << "[REJECTED] Order quantity cannot be zero.\n";
            return;
        }

        if (type == OrderType::Limit && limitPrice <= 0) {
            cout << "[REJECTED] Limit price must be positive.\n";
            return;
        }
 

        // 0.1: LIQUIDITY VALIDATION (FOK orders ONLY):-Verify if the entire quantity can be filled completely or not
        Money totalCost = 0;  
        if (tif == TimeInForce::FOK) {  
            // canFillCompletely will populate totalCost with the actual execution cost
            if (!canFillCompletely(u_id, side, type, limitPrice, qty, totalCost)) {
                cout << "[REJECTED] FOK Order rejected: cannot be fully filled (low liquidity or self-trade).\n";
                return;
            }  
        } 
        //0.2: early check 
        if(side==Side::Buy){

            // Limit Buys (Day, IOC, FOK) check for early exit
            if (type == OrderType::Limit) {
                Money requiredFunds = 0;
                if (!calculateNotional(limitPrice, qty, requiredFunds) || !user_mgr.lockFunds(u_id, requiredFunds)) {
                    cout << "[REJECTED] Buy Limit Order rejected: overflow or insufficient funds.\n";
                    return;
                }
            }
            // For Buy Market FOK: Lock the exact totalCost calculated by canFillCompletely!
            else if (type == OrderType::Market && tif==TimeInForce::FOK  && !user_mgr.lockFunds(u_id, totalCost)) {
                cout << "[REJECTED] FOK Market Buy rejected: insufficient funds for full fill.\n";
                return;
            }

        }
        // Lock Shares for Any Sell Order (Limit or Market) -> any tif (Day, FOK,IOC)
        else if (side == Side::Sell) {
            // Selling is simple: We only need to lock the shares. OrderType and TIF don't change this fact.
            if (!user_mgr.lockShares(u_id, qty)) {
                cout << "[REJECTED] Sell Order rejected: insufficient shares in inventory.\n";
                return;
            }
        }


        // --- STEP 1: CREATE NEW ORDER ---
        Order newOrder = {order_id, type, tif, side, limitPrice, qty, u_id};
        
        cout << fixed << setprecision(2);
        cout << "\n>>> [NEW ORDER] User " << u_id << " wants to " 
             << (side == Side::Buy ? "BUY " : "SELL ") << qty << " shares";
        if (type == OrderType::Limit) cout << " at Rs. " << toRupees(limitPrice);
        else cout << " at MARKET price";
        cout << " [TIF: " << (tif == TimeInForce::Day ? "DAY" : (tif == TimeInForce::IOC ? "IOC" : "FOK")) << "]\n";
        
        bool selfTradeBlocked = false;


        // --- STEP 2: BUY SIDE MATCHING & SETTLEMENT (Phase 5) ---
        if (side == Side::Buy) {

            while (newOrder.quantity > 0 && !book.asks.empty()) {
                auto bestAsk = book.asks.begin();
                Price sellerPrice = bestAsk->first; // Lowest available ask price

                // Stop if Limit Buy price is lower than the cheapest Seller
                if (newOrder.type == OrderType::Limit && newOrder.price < sellerPrice) break; 

                list<Order>& sellerList = bestAsk->second.orders;
                Order& topSeller = sellerList.front(); // FIFO time priority
                if (topSeller.user_id == newOrder.user_id){
                   cout << "[SELF-TRADE PREVENTED] User " << u_id << " would trade with own resting order.\n";
                   selfTradeBlocked = true;  
                   break;
                }
                Quantity tradeQty = min(newOrder.quantity, topSeller.quantity);
                
                Money tradeCost = 0;
                if (!calculateNotional(sellerPrice, tradeQty, tradeCost)) break;

                // lock funds for market order(day and ioc only fok is already done) bcz in market orders the price is not pre set by user so the best available price is first need to loack funds
                if (newOrder.type == OrderType::Market && newOrder.tif != TimeInForce::FOK){
                    if (!user_mgr.lockFunds(u_id, tradeCost)) {
                        cout << "[CANCELLED] Market Buy partial/full cancel for User " << u_id << " (Insufficient funds).\n";
                        newOrder.quantity = 0;
                        break;
                    }
                }
                
                // --- SETTLEMENT (one atomic call) ---
                // Price improvement: a Limit Buyer who pays less than their limit gets the difference back
                Money refund = 0;
                if (newOrder.type == OrderType::Limit && newOrder.price > sellerPrice) {
                    refund = (newOrder.price - sellerPrice) * static_cast<Money>(tradeQty);
                }

                if (!user_mgr.settleTrade(newOrder.user_id, topSeller.user_id, tradeCost, tradeQty, refund)) {
                    cout << "[ERROR] Settlement failed, trade skipped.\n";
                    
                    // Market Day/IOC locked this fund for each seller match so if that trade failed need to relese at that moment only
                    if (newOrder.type == OrderType::Market && newOrder.tif != TimeInForce::FOK) {
                        user_mgr.unlockFunds(u_id, tradeCost);
                    }
                    break;
                }

                ltp = sellerPrice;
                
                cout << "[TRADE EXECUTED] " << tradeQty << " shares @ Rs. " << toRupees(ltp)
                     << " (Buyer: User " << newOrder.user_id << ", Seller: User " << topSeller.user_id << ")\n";

                // Update quantities
                newOrder.quantity -= tradeQty;
                topSeller.quantity -= tradeQty;
                bestAsk->second.totalVolume -= tradeQty;

                // Remove filled orders from list & orderlookup table
                if (topSeller.quantity == 0){
                    // filled/executed orders must be removed from the orderlookup table.
                    book.orderLookup.erase(topSeller.id);
                    sellerList.pop_front();
                }
                if (sellerList.empty()) book.asks.erase(bestAsk);
            }
        }
        // --- STEP 3: SELL SIDE MATCHING & SETTLEMENT (Phase 5) ---
        else {
            while (newOrder.quantity > 0 && !book.bids.empty()) {
                auto bestBid = book.bids.begin();
                Price buyerPrice = bestBid->first; // Highest available bid price

                // Stop if Limit Sell price is higher than the highest Buyer
                if (newOrder.type == OrderType::Limit && newOrder.price > buyerPrice) {
                    break;
                }

                list<Order>& buyerList = bestBid->second.orders;
                Order& topBuyer = buyerList.front();
                if (topBuyer.user_id == newOrder.user_id){
                    cout << "[SELF-TRADE PREVENTED] User " << u_id << " would trade with own resting order.\n";
                    selfTradeBlocked = true;
                    break;
                }
                Quantity tradeQty = min(newOrder.quantity, topBuyer.quantity);

                Money tradeCost = 0;
                if (!calculateNotional(buyerPrice, tradeQty, tradeCost)) {
                    break;
                }

                // --- SETTLEMENT (one atomic call) ---
                // Resting buyer trades at their own limit price, so there is never a refund here
                if (!user_mgr.settleTrade(topBuyer.user_id, newOrder.user_id, tradeCost, tradeQty, 0)) {
                    cout << "[ERROR] Settlement failed, trade skipped.\n";
                    break;
                }

                ltp = buyerPrice;
                cout << "[TRADE EXECUTED] " << tradeQty << " shares @ Rs. " << toRupees(ltp)
                     << " (Seller: User " << newOrder.user_id << ", Buyer: User " << topBuyer.user_id << ")\n";

                newOrder.quantity -= tradeQty;
                topBuyer.quantity -= tradeQty;
                bestBid->second.totalVolume -= tradeQty;

                // remove the executed orders from the list & orderlookup table
                if (topBuyer.quantity == 0){
                    // filled/executed orders must be removed from the orderlookup table as they executed.
                    book.orderLookup.erase(topBuyer.id);
                    buyerList.pop_front(); 
                } 
                if (buyerList.empty()) book.bids.erase(bestBid);
            }
        }
        
       // --- STEP 4: HANDLE REMAINING UNFILLED QUANTITY ---
        if (newOrder.quantity > 0) {
            // Only Day orders are allowed to rest in the book and should not be selftrade case 
            //Market Orders ko KABHI bhi waitlist mein nahi daala jata.

            if (!selfTradeBlocked && newOrder.tif == TimeInForce::Day && newOrder.type == OrderType::Limit) {
                book.addToWaitlist(newOrder);
                cout << "[WAITLIST] User " << newOrder.user_id << "'s remaining " 
                     << newOrder.quantity<< " shares added to book. (Order ID: " << newOrder.id << ")\n";
            } 
            else {
                // Limit Buy: cash was reserved for the FULL quantity at its limit price
                if (newOrder.side == Side::Buy && newOrder.type == OrderType::Limit) {
                    Money unspentFunds = 0;
                    calculateNotional(newOrder.price, newOrder.quantity, unspentFunds);
                    user_mgr.unlockFunds(newOrder.user_id, unspentFunds);
                }
                // Any Sell (Limit or Market): shares were reserved for the FULL quantity
                if (newOrder.side == Side::Sell) {
                    user_mgr.unlockShares(newOrder.user_id, newOrder.quantity);
                }
                cout << "[CANCELLED] Unfilled quantity (" << newOrder.quantity << " shares) cancelled"
                     << (selfTradeBlocked ? " due to self-trade prevention.\n" : " due to TIF rules.\n");
            }
        }
    }
};