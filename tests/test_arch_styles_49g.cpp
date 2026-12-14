// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 49G (docs/commands/batch49_styles.md, "49G 补充"): eleven contemporary Chinese architects and practices added to
// 49E's library. Their files carry 49E's note, so arch_styles_49e_library / _lookup / _comparison_masses cover them the
// same way (schema, inheritance, own about layer, works and overrides, aliases, components, both masses in m and mm).
// Here: each is found by its Chinese and English name, its practice name and its partners' names (describe_style /
// Style=, find_styles, find_styles by architect), its works resolve to its own file, and 49F's phrases read it.
// Also the Case Study House programme (a style of its own under mid-century-modern) and six of its architects under it.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "core/arch/ArchStyle.h"
#include "core/arch/ArchStylePhrase.h"
#include "testing.h"

namespace st = dn::arch::style;

namespace {

struct Entry {
    const char* id;
    std::vector<const char*> names;     // names it resolves by (Chinese, English, practice, partners)
    std::vector<const char*> partners;  // find_styles by architect
    std::vector<const char*> works;     // work names that must give this file first
};

const std::vector<Entry>& entries()
{
    static const std::vector<Entry> v{
        {"yung-ho-chang", {"张永和", "Yung Ho Chang", "非常建筑", "Atelier FCJZ", "FCJZ"}, {"Yung Ho Chang"}, {"Split House", "Jishou Art Museum", "Vertical Glass House"}},
        {"ma-qingyun", {"马清运", "Ma Qingyun", "马达思班", "MADA s.p.a.m."}, {"Ma Qingyun"}, {"Father's House (Well Hall)", "Tianyi Square"}},
        {"cui-kai", {"崔愷", "崔恺", "Cui Kai"}, {"Cui Kai"}, {"Yinxu Museum", "Desheng Shangcheng Offices"}},
        {"urbanus", {"都市实践", "URBANUS", "刘晓都", "孟岩", "王辉", "Liu Xiaodu", "Meng Yan"}, {"Liu Xiaodu", "Meng Yan", "Wang Hui"},
         {"Tulou Collective Housing", "Dafen Art Museum"}},
        {"open-architecture", {"OPEN建筑事务所", "OPEN Architecture", "李虎", "黄文菁", "Li Hu", "Huang Wenjing"}, {"Li Hu", "Huang Wenjing"},
         {"UCCA Dune Art Museum", "Chapel of Sound"}},
        {"atelier-deshaus", {"大舍", "Atelier Deshaus", "Deshaus", "柳亦春", "Liu Yichun", "陈屹峰"}, {"Liu Yichun", "Chen Yifeng"},
         {"Long Museum West Bund", "Xiayu Kindergarten"}},
        {"zhu-pei", {"朱锫", "Zhu Pei", "Studio Zhu-Pei", "朱锫建筑设计事务所"}, {"Zhu Pei"}, {"Jingdezhen Imperial Kiln Museum", "Digital Beijing"}},
        {"neri-hu", {"如恩", "Neri&Hu", "Neri & Hu", "郭锡恩", "胡如珊", "Lyndon Neri", "Rossana Hu"}, {"Lyndon Neri", "Rossana Hu"},
         {"The Waterhouse at South Bund", "Aranya Art Center"}},
        {"hua-li", {"华黎", "Hua Li", "迹·建筑事务所", "Trace Architecture Office"}, {"Hua Li"}, {"Gaoligong Museum of Handcraft Paper", "Wuyishan Bamboo Raft Factory"}},
        {"zhang-lei", {"张雷", "Zhang Lei", "张雷联合建筑事务所", "AZL Architects"}, {"Zhang Lei"}, {"Concrete Slit House", "Avant-Garde Ruralation Library"}},
        {"tong-ming", {"童明", "Tong Ming", "童明工作室", "TM Studio"}, {"Tong Ming"}, {"Dongs' House Restaurant", "Suquan Yuan"}},
        // the Case Study House programme and its architects not in 49E (Neutra, Schindler, Saarinen are; linked, not repeated)
        {"case-study-house", {"Case Study House", "Case Study Houses", "CSH", "案例研究住宅"}, {}, {"Case Study House No. 28"}},
        {"pierre-koenig", {"Pierre Koenig", "Koenig", "皮埃尔·柯尼希"}, {"Pierre Koenig"}, {"Stahl House", "Case Study House No. 21"}},
        {"craig-ellwood", {"Craig Ellwood", "Ellwood", "克雷格·埃尔伍德"}, {"Craig Ellwood"}, {"Case Study House No. 16", "Art Center College of Design"}},
        {"charles-and-ray-eames", {"Charles and Ray Eames", "Eames", "Charles Eames", "Ray Eames", "伊姆斯"}, {"Charles Eames", "Ray Eames"},
         {"Eames House", "Entenza House"}},
        {"raphael-soriano", {"Raphael Soriano", "Soriano", "索里亚诺"}, {"Raphael Soriano"}, {"Shulman House", "Case Study House 1950"}},
        {"a-quincy-jones", {"A. Quincy Jones", "A·昆西·琼斯"}, {"A. Quincy Jones"}, {"Eichler Homes", "Sunnylands"}},
        {"edward-killingsworth", {"Edward Killingsworth", "Killingsworth", "基林斯沃思"}, {"Edward Killingsworth"}, {"Opdahl House", "Case Study House No. 25"}},
    };
    return v;
}

std::string idOf(const std::string& n)
{
    dn::json::Value s;
    std::string why;
    return st::resolve(n, s, why) ? s.str("id") : std::string("(none)");
}

std::string first(const std::vector<st::Found>& f) { return f.empty() ? std::string("(none)") : f[0].id; }

}  // namespace

// Every 49G file is in the library under 49E's note, so 49E's tests check it like the rest.
TEST(arch_styles_49g_files)
{
    const auto lib = st::libraryIds();
    for (const Entry& e : entries()) {
        const bool in = std::find(lib.begin(), lib.end(), e.id) != lib.end();
        if (!in) std::printf("    %s not in the library\n", e.id);
        CHECK(in);
        if (!in) continue;
        const auto v = dn::json::parse(st::libraryText(e.id));
        CHECK(v && v->str("_note").find("Card 49E") != std::string::npos && v->str("_note").find("49G") != std::string::npos);
        CHECK(v && st::validate(*v).empty());
    }
}

// Names, partners, works and phrases find the right file.
TEST(arch_styles_49g_lookup)
{
    for (const Entry& e : entries()) {
        for (const char* n : e.names) {
            const std::string got = idOf(n), f = first(st::find(n));
            if (got != e.id || f != e.id) std::printf("    \"%s\": resolve %s, find_styles %s (want %s)\n", n, got.c_str(), f.c_str(), e.id);
            CHECK(got == e.id);
            CHECK(f == e.id);
        }
        for (const char* p : e.partners) {
            const std::string f = first(st::find("", "", "", p));
            if (f != e.id) std::printf("    architect=%s: %s (want %s)\n", p, f.c_str(), e.id);
            CHECK(f == e.id);
        }
        for (const char* w : e.works) {
            const auto got = st::stylesWithWork(w);
            const std::string f = first(st::find(w));
            if (got.empty() || got[0] != e.id || f != e.id)
                std::printf("    work \"%s\": %s, find_styles %s (want %s)\n", w, got.empty() ? "nothing" : got[0].c_str(), f.c_str(), e.id);
            CHECK(!got.empty() && got[0] == e.id);
            CHECK(f == e.id);
        }
    }
    // a work's overrides land on its style
    dn::json::Value s;
    std::string why, names;
    CHECK(st::resolve("hua-li", s, why));
    CHECK(st::applyWork(s, "wuyishan bamboo raft factory", names));
    CHECK(st::text(s, "roof", "type") == "shed");
    // the programme's architects inherit it; the ones already in 49E stay where they were
    for (const char* id : {"pierre-koenig", "craig-ellwood", "charles-and-ray-eames", "raphael-soriano", "a-quincy-jones", "edward-killingsworth"}) {
        dn::json::Value t;
        std::string w2;
        CHECK(st::resolve(id, t, w2) && t.get("_chain") && t.get("_chain")->items.size() > 2 && t.get("_chain")->items[1].s == "case-study-house");
    }
    CHECK(first(st::find("", "", "", "Neutra")) == "richard-neutra");
    CHECK(first(st::find("", "", "", "Saarinen")) == "eero-saarinen");
    CHECK(first(st::find("Stahl House")) == "pierre-koenig");
    // the short practice words alone stay with the movements (no bare "OPEN" / "TAO" alias)
    CHECK(first(st::find("open ground floor")) != "open-architecture");
}

// 49F's phrases: "张永和那样的", "像大舍的作品", "in the style of Neri&Hu", "参考朱锫的御窑博物馆".
TEST(arch_styles_49g_phrases)
{
    struct P {
        const char* phrase;
        const char* base;
        const char* work;  // empty: none
    };
    for (const P& p : std::vector<P>{{"张永和那样的", "yung-ho-chang", ""},
                                     {"像大舍的作品", "atelier-deshaus", ""},
                                     {"参考如恩的风格", "neri-hu", ""},
                                     {"像都市实践那样，但用坡屋顶", "urbanus", ""},
                                     {"in the style of Neri&Hu", "neri-hu", ""},
                                     {"like OPEN Architecture but with red brick", "open-architecture", ""},
                                     {"after Zhu Pei's Jingdezhen Imperial Kiln Museum", "zhu-pei", "Jingdezhen Imperial Kiln Museum"},
                                     {"参考华黎的Gaoligong Museum of Handcraft Paper", "hua-li", "Gaoligong Museum of Handcraft Paper"},
                                     {"七分张雷三分童明", "zhang-lei", ""},
                                     {"像 Case Study House 那样的", "case-study-house", ""},
                                     {"像案例研究住宅那样，但用坡屋顶", "case-study-house", ""},
                                     {"in the style of the Case Study Houses", "case-study-house", ""},
                                     {"after Koenig's Stahl House", "pierre-koenig", "Stahl House"},
                                     {"参考 Stahl House", "pierre-koenig", "Stahl House"},
                                     {"like the Eames House", "charles-and-ray-eames", "Eames House"}}) {
        const st::Reading r = st::readPhrase(p.phrase);
        const bool ok = r.base == p.base && r.unknown.empty() && (!*p.work || r.work == p.work);
        if (!ok) std::printf("    \"%s\": base %s, work %s, %zu unknown (want %s)\n", p.phrase, r.base.c_str(), r.work.c_str(), r.unknown.size(), p.base);
        CHECK(ok);
        dn::json::Value s;
        std::string why;
        CHECK(st::styleOf(r, s, why));
        CHECK(st::validate(s).empty());
    }
    // the mix: 30% Tong Ming under Zhang Lei
    const st::Reading r = st::readPhrase("七分张雷三分童明");
    bool tong = false;
    for (const auto& part : r.parts) tong = tong || (part.id == "tong-ming" && std::abs(part.weight - 0.3) < 1e-6);
    CHECK(tong);
}
