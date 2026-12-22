// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Minimal IFC4 STEP writer (ISO-10303-21).

#include <string>
#include <unordered_map>
#include <vector>

namespace dn {

class Ifc4Writer {
public:
    int count() const { return int(m_entities.size()); }
    int add(std::string entityLine);
    std::string ref(int id) const;
    std::string str(const std::string& value) const;
    std::string guidStr(const std::string& guid) const;
    std::string real(double v) const;
    std::string point3(double x, double y, double z) const;
    bool write(const std::string& path, const std::string& fileName, const std::string& appName) const;

private:
    std::vector<std::string> m_entities;
};

}  // namespace dn
