#include "rapport/Rapport.h"

#include "document/Document.h"

#include <gtest/gtest.h>

#include <set>

using namespace loom;

namespace {

std::vector<RapportSettings> everyKind()
{
    std::vector<RapportSettings> all;
    for (const RapportShift shift : {RapportShift::None, RapportShift::Columns, RapportShift::Rows,
                                     RapportShift::HalfDrop, RapportShift::Brick}) {
        for (int mirror = 0; mirror < 4; ++mirror) {
            for (const int amount : {5, -4, 23}) {
                RapportSettings settings;
                settings.preview = true;
                settings.shiftMode = shift;
                settings.shift = amount;
                settings.mirrorX = (mirror & 1) != 0;
                settings.mirrorY = (mirror & 2) != 0;
                settings.repeatsX = 4;
                settings.repeatsY = 5;
                all.push_back(settings);
            }
        }
    }
    return all;
}

} // namespace

TEST(Rapport, InstancesCoverTheExtentExactlyOnce)
{
    const Size design{11, 9};
    for (const RapportSettings& settings : everyKind()) {
        const RapportLayout layout(settings, design);
        const Rect extent = layout.extent();
        EXPECT_EQ(extent.size(), (Size{44, 45}));
        std::vector<int> hits(static_cast<std::size_t>(extent.size().area()));
        for (const RapportInstance& copy : layout.instancesIn(extent)) {
            const Rect box = Rect{copy.origin.x, copy.origin.y, 11, 9}.intersected(extent);
            for (int y = box.top(); y < box.bottom(); ++y) {
                for (int x = box.left(); x < box.right(); ++x)
                    ++hits[static_cast<std::size_t>((y - extent.y) * extent.width + x - extent.x)];
            }
        }
        for (const int count : hits)
            ASSERT_EQ(count, 1) << int(settings.shiftMode) << " shift " << settings.shift;
    }
}

TEST(Rapport, LocateAgreesWithTheInstances)
{
    const Size design{11, 9};
    for (const RapportSettings& settings : everyKind()) {
        const RapportLayout layout(settings, design);
        for (int y = -40; y < 40; ++y) {
            for (int x = -40; x < 40; ++x) {
                const RapportLayout::Hit hit = layout.locate({x, y});
                ASSERT_TRUE(Rect::fromSize(design).contains(hit.pixel));
                ASSERT_EQ(layout.instance(hit.instance.column, hit.instance.row), hit.instance);
            }
        }
        EXPECT_EQ(layout.locate({4, 5}).pixel, (Point{4, 5})) << "the design itself stays in place";
    }
}

TEST(Rapport, ProjectFindsEveryCopyOfAPixel)
{
    const Size design{11, 9};
    for (const RapportSettings& settings : everyKind()) {
        const RapportLayout layout(settings, design);
        const Rect extent = layout.extent();
        std::set<std::pair<int, int>> expected;
        for (int y = extent.top(); y < extent.bottom(); ++y) {
            for (int x = extent.left(); x < extent.right(); ++x) {
                if (layout.locate({x, y}).pixel == Point{3, 7})
                    expected.insert({x, y});
            }
        }
        std::set<std::pair<int, int>> found;
        for (const Rect& r : layout.project({3, 7, 1, 1}))
            found.insert({r.x, r.y});
        EXPECT_EQ(found, expected);
    }
}

TEST(Rapport, DrawingAcrossContinuesOnTheOppositeSide)
{
    for (const RapportSettings& kind : everyKind()) {
        DocumentState state = DocumentState::create({150, 140}, kWhite);
        state.rapport = kind;
        state.rapport.drawAcross = true;
        const RapportLayout layout(state.rapport, state.size);
        Document document(state);
        const auto edit = document.beginPixelEdit(1, "Span");
        edit->fillSpan(-7, -40, 200, kBlack);
        edit->commit();
        std::set<std::pair<int, int>> expected;
        for (int x = -40; x < 200; ++x) {
            const Point p = layout.locate({x, -7}).pixel;
            expected.insert({p.x, p.y});
        }
        for (int y = 0; y < 140; ++y) {
            for (int x = 0; x < 150; ++x)
                ASSERT_EQ(document.activeLayer()->pixels.pixel(x, y) == kBlack, expected.contains({x, y}));
        }
    }
}
