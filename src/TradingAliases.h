
#pragma once

#include <cstdint>

// Alias banaya taaki code clean aur readable dikhe

// All money values are represented in paise.
using Money = std::int64_t; // Amount in paise to support integer calculation instead of double due to their nearby approximate storage.

// Price per share, represented in paise per share.
using Price = std::int64_t;

// Whole-share quantities.
using Quantity = std::uint64_t;

// Unique identifiers.
using UserId = std::uint64_t;
using OrderId = std::uint64_t;


// Order direction.
enum class Side {
    Buy,
    Sell
};

// Order execution type.
enum class OrderType {
    Limit,
    Market
};

// Time-in-Force :-// how long the order will live (Time) and exist int the system and undergo ececution.
enum class TimeInForce { 
    Day,     // for current day only allows partial fills and waitlist
    FOK,   // fill or kill: No partial fills allowed, no waitlist entry, Ya toh poora 100% ek sath fill ho, warna ek bhi share mat lo
    IOC    // Immediate-or-Cancel : partial fill allowed but don't add remaing order in waitlist
};


