// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Shadows (docs/commands/shadows.md): the sun from date, time and place; the sun's view holding the objects and their
// shadows; Shadows and ShadowSettings.
#include <cmath>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Shadows.h"
#include "testing.h"

TEST(shadows_sun_moves_with_the_time)
{
    dn::ShadowSettings s;  // 30° N, 120° E, UTC+8, 2026-11-15
    s.hours = 9;
    double az9 = 0, alt9 = 0;
    const auto morning = dn::sunDirection(s, &az9, &alt9);
    s.hours = 15;
    double az15 = 0, alt15 = 0;
    const auto afternoon = dn::sunDirection(s, &az15, &alt15);
    CHECK(morning && afternoon);
    // Morning: the sun in the south-east (x > 0), shadows to the west; afternoon south-west, shadows to the east.
    CHECK(morning && morning->x > 0 && morning->y < 0 && az9 > 90 && az9 < 180);
    CHECK(afternoon && afternoon->x < 0 && afternoon->y < 0 && az15 > 180 && az15 < 270);
    CHECK(alt9 > 10 && alt15 > 10 && alt9 < 50);
    // Noon in midsummer is higher than in November.
    s.hours = 12;
    double altNov = 0, altJun = 0;
    dn::sunDirection(s, nullptr, &altNov);
    s.month = 6, s.day = 21;
    dn::sunDirection(s, nullptr, &altJun);
    CHECK(altJun > altNov + 30);
    // Night: no sun.
    s.hours = 22;
    CHECK(!dn::sunDirection(s));
}

TEST(shadows_sun_view_holds_objects_and_ground)
{
    ON_BoundingBox box(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 10, 20));
    ON_3dVector toSun(-1, -1, 1);
    toSun.Unitize();
    const ON_Xform m = dn::sunClip(toSun, box, true);
    auto inside = [&](ON_3dPoint p) {
        p.Transform(m);
        return std::abs(p.x) <= 1 && std::abs(p.y) <= 1 && std::abs(p.z) <= 1;
    };
    ON_3dPoint c[8];
    box.GetCorners(c);
    bool all = true;
    for (const auto& p : c) all = all && inside(p);
    CHECK(all);
    // The top's shadow on the ground (along the sunlight from the far top corner) is inside too.
    const ON_3dPoint top(10, 10, 20);
    CHECK(inside(top - (20 / toSun.z) * toSun));
    // Nearer the sun is less deep.
    ON_3dPoint a(5, 5, 20), b(5, 5, 0);
    a.Transform(m), b.Transform(m);
    CHECK(a.z < b.z);
}

TEST(shadows_commands)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::setShadowSettings({});
    run.typed("Shadows");
    CHECK(dn::shadowSettings().on);
    run.typed("Shadows");
    CHECK(!dn::shadowSettings().on);
    run.start("ShadowSettings", "Shadows=Yes Time=09:30 Date=2026-06-21 Latitude=40 Strength=80 Ground=No");
    const auto& s = dn::shadowSettings();
    CHECK(s.on && std::abs(s.hours - 9.5) < 1e-9 && s.month == 6 && s.day == 21 && std::abs(s.latitude - 40) < 1e-9);
    CHECK(std::abs(s.strength - 0.8) < 1e-9 && !s.ground);
    run.typed("ShadowSettings");
    CHECK(run.active());
    run.typed("Time=16:00");
    CHECK(std::abs(dn::shadowSettings().hours - 16) < 1e-9);  // the viewports follow while typing
    run.input(dn::Input::enter());
    CHECK(!run.active());
    dn::setShadowSettings({});
}

TEST(shadows_time_zone_follows_longitude)
{
    // A file placed in Seattle, opened with the zone still at UTC+8: 12:30 was the middle of the night there.
    dn::ShadowSettings s;
    s.year = 2026, s.month = 12, s.day = 1, s.hours = 12.5, s.latitude = 47.6, s.longitude = -122.3;
    CHECK(!dn::zoneFits(s.longitude, s.timeZone) && !dn::sunDirection(s));
    dn::setLongitude(s, -122.3);
    CHECK(s.timeZone == -8 && dn::sunDirection(s).has_value());
    // A zone that fits stays (half hours, a place off its zone's middle), and the date line is no gap.
    s.timeZone = 5.5;
    dn::setLongitude(s, 77.2);
    CHECK(s.timeZone == 5.5);
    CHECK(dn::zoneFits(179, -12) && dn::zoneFits(87.6, 8));
    // The command: the zone follows a longitude typed alone, a zone typed on the line holds.
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::setShadowSettings({});
    run.start("ShadowSettings", "Longitude=-122.3");
    CHECK(dn::shadowSettings().timeZone == -8);
    run.start("ShadowSettings", "TimeZone=8 Longitude=87.6");
    CHECK(dn::shadowSettings().timeZone == 8);
    dn::setShadowSettings({});
}
