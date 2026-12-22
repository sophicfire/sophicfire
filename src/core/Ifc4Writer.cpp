// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Ifc4Writer.h"

#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace dn {

int Ifc4Writer::add(std::string entityLine)
{
    m_entities.push_back(std::move(entityLine));
    return int(m_entities.size());
}

std::string Ifc4Writer::ref(int id) const
{
    return "#" + std::to_string(id);
}

std::string Ifc4Writer::str(const std::string& value) const
{
    if (value.empty()) return "$";
    std::string out = "'";
    for (unsigned char c : value) {
        if (c == '\'') out += "''";
        else out += char(c);
    }
    out += "'";
    return out;
}

std::string Ifc4Writer::guidStr(const std::string& guid) const
{
    return "'" + guid + "'";
}

std::string Ifc4Writer::real(double v) const
{
    if (!std::isfinite(v)) return "0.";
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.6f", v);
    std::string s = buf;
    while (s.size() > 2 && s.back() == '0' && s[s.size() - 2] != '.') s.pop_back();
    if (s.find('.') == std::string::npos) s += ".";
    return s;
}

std::string Ifc4Writer::point3(double x, double y, double z) const
{
    return "(" + real(x) + "," + real(y) + "," + real(z) + ")";
}

bool Ifc4Writer::write(const std::string& path, const std::string& fileName, const std::string& appName) const
{
    std::ofstream out(std::filesystem::u8path(path), std::ios::binary | std::ios::trunc);
    if (!out) return false;
    std::time_t now = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &now);
#else
    localtime_r(&now, &tm);
#endif
    char stamp[32];
    std::strftime(stamp, sizeof stamp, "%Y-%m-%dT%H:%M:%S", &tm);
    out << "ISO-10303-21;\nHEADER;\n";
    out << "FILE_DESCRIPTION(('ViewDefinition [CoordinationView]','ViewDefinition [ReferenceView_V1.0]'),'2;1');\n";
    out << "FILE_NAME(" << str(fileName) << "," << str(stamp) << ",(" << str(appName) << "),(''),"
        << str(appName) << "," << str(appName) << ",'');\n";
    out << "FILE_SCHEMA(('IFC4'));\nENDSEC;\nDATA;\n";
    for (size_t i = 0; i < m_entities.size(); ++i)
        out << "#" << (i + 1) << "=" << m_entities[i] << ";\n";
    out << "ENDSEC;\nEND-ISO-10303-21;\n";
    return bool(out);
}

}  // namespace dn
