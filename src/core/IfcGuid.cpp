// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "IfcGuid.h"

#include "opennurbs.h"

namespace dn {

namespace {

constexpr char kChars[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_$";

// 128-bit value as 22 IFC digits, most significant first.
std::string encode128(unsigned char b[16])
{
    // Work in base 64 from the 16 bytes, high byte first.
    unsigned char digits[22] = {};
    for (int i = 0; i < 16; ++i) {
        int carry = b[i];
        for (int j = 21; j >= 0; --j) {
            carry += digits[j] * 256;
            digits[j] = static_cast<unsigned char>(carry % 64);
            carry /= 64;
        }
    }
    std::string out(22, '0');
    for (int i = 0; i < 22; ++i) out[size_t(i)] = kChars[digits[i]];
    return out;
}

}  // namespace

std::string newIfcGuid()
{
    ON_UUID id;
    ON_CreateUuid(id);
    // RFC 4122 order: Data1, Data2, Data3 big-endian, then Data4.
    unsigned char b[16] = {
        static_cast<unsigned char>((id.Data1 >> 24) & 0xff),
        static_cast<unsigned char>((id.Data1 >> 16) & 0xff),
        static_cast<unsigned char>((id.Data1 >> 8) & 0xff),
        static_cast<unsigned char>(id.Data1 & 0xff),
        static_cast<unsigned char>((id.Data2 >> 8) & 0xff),
        static_cast<unsigned char>(id.Data2 & 0xff),
        static_cast<unsigned char>((id.Data3 >> 8) & 0xff),
        static_cast<unsigned char>(id.Data3 & 0xff),
        id.Data4[0], id.Data4[1], id.Data4[2], id.Data4[3],
        id.Data4[4], id.Data4[5], id.Data4[6], id.Data4[7],
    };
    return encode128(b);
}

}  // namespace dn
