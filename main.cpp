#include "OrderBook.h"
#include "TradeEngine.h"

int main() {
    OrderBook book;
    TradeEngine engine(book);

    // 1. Zameen tayar karo (Makers - Waitlist)
    engine.processOrder(Side::Sell, OrderType::Limit, 122.00, 100, "Amit");
    engine.processOrder(Side::Sell, OrderType::Limit, 123.00, 200, "Rahul");
    engine.processOrder(Side::Buy, OrderType::Limit, 119.00, 150, "Neha");

    book.printMarketDepth(engine.getLTP());

    // 2. Aggressive Market Order (Taker aaya!)
    // Kabir aaya aur usne bina daam dekhe Market price par 120 shares Buy kiye
    engine.processOrder(Side::Buy, OrderType::Market, 0.0, 120, "Kabir");

    book.printMarketDepth(engine.getLTP());

    return 0;
}