// Thread colours taken from the design.

#include "textile/JacquardJob.h"
#include "textile/CompoundWeave.h"
#include "textile/ThreadSelection.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

namespace loom {
namespace {

constexpr Rgba8 kA{200, 0, 0, 255};
constexpr Rgba8 kB{0, 200, 0, 255};
constexpr Rgba8 kC{0, 0, 200, 255};
constexpr Rgba8 kYarnA{100, 0, 0, 255};
constexpr Rgba8 kYarnB{0, 100, 0, 255};
constexpr Rgba8 kYarnC{0, 0, 100, 255};

/// One letter per pixel; a point is transparent.
DocumentState design(const std::vector<std::string>& rows)
{
    const Size size{static_cast<int>(rows[0].size()), static_cast<int>(rows.size())};
    DocumentState state = DocumentState::create(size, kTransparent);
    for (int y = 0; y < size.height; ++y) {
        for (int x = 0; x < size.width; ++x) {
            const char c = rows[static_cast<std::size_t>(y)][static_cast<std::size_t>(x)];
            if (c != '.')
                state.layers[0].pixels.setPixel(x, y, c == 'A' ? kA : c == 'B' ? kB : kC);
        }
    }
    return state;
}

const std::vector<YarnRule> kWefts{{kA, false, 0, kYarnA}, {kB, false, 0, kYarnB}, {kC, false, 0, kYarnC}};

TEST(ThreadGroups, FindTheShortestRepeat)
{
    EXPECT_EQ(threadGroups({kA, kA, kB, kA, kA, kB}), (std::vector<ThreadGroup>{{kA, 2}, {kB, 1}}));
    EXPECT_EQ(threadGroups({kA, kA, kA}), (std::vector<ThreadGroup>{{kA, 1}}));
    // The period of 3 does not divide 5 threads, so the sequence is not shortened.
    EXPECT_EQ(threadGroups({kA, kA, kB, kA, kA}), (std::vector<ThreadGroup>{{kA, 2}, {kB, 1}, {kA, 2}}));
    for (const std::vector<Rgba8>& threads : {std::vector<Rgba8>{kA, kB, kA, kB, kC}, std::vector<Rgba8>{kB}})
        EXPECT_EQ(threadColors(threadGroups(threads), static_cast<int>(threads.size())), threads);
}

TEST(ThreadSelection, EachRowBringsItsYarn)
{
    // By hand: rows need nothing, A, A over B, B over A, nothing, C.
    const DocumentState state = design({"....", "A...", "AAB.", "ABB.", "....", "..CC"});
    const ThreadSelection result = selectThreads(state, {}, kWefts).value();
    ASSERT_EQ(result.systems.size(), 1U);
    EXPECT_FALSE(result.systems[0].warp);
    EXPECT_EQ(threadColors(result.systems[0].colors, 6),
              (std::vector<Rgba8>{kYarnA, kYarnA, kYarnA, kYarnB, kYarnB, kYarnC}));
    ASSERT_EQ(result.missing.size(), 2U);
    EXPECT_EQ(result.missing[0], (MissingYarn{false, 0, 2, 1, kYarnB, 2}));
    EXPECT_EQ(result.missing[1], (MissingYarn{false, 0, 3, 1, kYarnA, 0}));
}

TEST(ThreadSelection, SeveralPicksShareTheYarns)
{
    TextileData data;
    data.picksPerPixel = 3;
    const ThreadSelection result = selectThreads(design({"AAB.", "BBBB"}), data, kWefts).value();
    EXPECT_EQ(threadColors(result.systems[0].colors, 6),
              (std::vector<Rgba8>{kYarnA, kYarnB, kYarnA, kYarnB, kYarnB, kYarnB}));
    EXPECT_EQ(result.missingCount, 0U);
}

TEST(ThreadSelection, SystemsAndWarpsAreChosenApart)
{
    TextileData data;
    addWeftSystem(data, {"Pattern", {{kBlack, 1}}});
    const std::vector<YarnRule> rules{{kA, false, 0, kYarnA}, {kB, false, 1, kYarnB}, {kC, true, 0, kYarnC}, {kA, true, 0, kYarnA}};
    const ThreadSelection result = selectThreads(design({"ACB", "ACB"}), data, rules).value();
    ASSERT_EQ(result.systems.size(), 3U);
    EXPECT_TRUE(result.systems[0].warp);
    EXPECT_EQ(threadColors(result.systems[0].colors, 3), (std::vector<Rgba8>{kYarnA, kYarnC, kYarnC}));
    EXPECT_EQ(result.systems[1].colors, (std::vector<ThreadGroup>{{kYarnA, 1}}));
    EXPECT_EQ(result.systems[2].index, 1);
    EXPECT_EQ(result.systems[2].colors, (std::vector<ThreadGroup>{{kYarnB, 1}}));
    EXPECT_EQ(result.missingCount, 0U) << "each yarn has a system of its own";
    EXPECT_TRUE(selectThreads(design({"..."}), data, rules).value().systems.empty());
}

TEST(ThreadSelection, TheCheckFindsYarnsThatAreNotBroughtIn)
{
    const DocumentState state = design({"AA", "AA", "BB", "AB", "AB", "AA"});
    TextileData data;
    data.yarnRules = kWefts;
    data.weft = selectThreads(state, data, kWefts).value().systems[0].colors;
    std::vector<MissingYarn> missing = findMissingYarns(state, data).value();
    ASSERT_EQ(missing.size(), 1U);
    EXPECT_EQ(missing[0], (MissingYarn{false, 0, 3, 2, kYarnB, 1})) << "two neighbouring rows are one place";

    // Changed by hand: now the yarn of the third row is missing as well.
    setThreadColor(data, false, 0, 2, 2, kYarnA, state.size);
    EXPECT_EQ(threadColors(data.weft, 6), std::vector<Rgba8>(6, kYarnA));
    missing = findMissingYarns(state, data).value();
    ASSERT_EQ(missing.size(), 1U);
    EXPECT_EQ(missing[0].line, 2);
    EXPECT_EQ(missing[0].lines, 3);
    const JacquardJob job = prepareJacquard(state, data).value();
    const auto found = std::find_if(job.findings.begin(), job.findings.end(), [](const Finding& item) {
        return describe(item) == "The design needs the yarn #006400 in rows 3 to 5, but no pick of weft system 1 has it there.";
    });
    ASSERT_NE(found, job.findings.end());
    EXPECT_EQ(*found->place, (Rect{0, 2, 1, 3}));
}

TEST(ThreadSelection, TooManyColoursAreShownWhereTheyComeIn)
{
    TextileData data;
    data.weft = {{kA, 3}, {kB, 1}, {kA, 1}, {kC, 1}};
    data.machine.maxWeftColors = 1;
    const JacquardJob job = prepareJacquard(DocumentState::create({6, 6}, kWhite), data).value();
    std::vector<std::string> texts;
    for (const Finding& item : job.findings)
        texts.push_back(describe(item));
    const auto at = std::find(texts.begin(), texts.end(), "Colour 3 of the weft, #0000C8, comes in at pick 6 for the first time.");
    ASSERT_NE(at, texts.end());
    EXPECT_EQ(*job.findings[static_cast<std::size_t>(at - texts.begin())].place, (Rect{0, 5, 6, 1}));
}

TEST(ThreadSelection, RulesFollowTheSystems)
{
    TextileData data;
    addWeftSystem(data, {"2", {{kBlack, 1}}});
    addWeftSystem(data, {"3", {{kBlack, 1}}});
    data.yarnRules = {{kA, false, 0, kYarnA}, {kB, false, 1, kYarnB}, {kC, false, 2, kYarnC}};
    removeWeftSystem(data, 1);
    ASSERT_EQ(data.yarnRules.size(), 2U);
    EXPECT_EQ(data.yarnRules[1].system, 1);
    EXPECT_TRUE(checkTextileData(data).ok());
    data.yarnRules[1].system = 2;
    EXPECT_FALSE(checkTextileData(data).ok());
}

TEST(ThreadSelection, KnowsWhichSystemOneSees)
{
    TextileData data;
    EXPECT_EQ(systemOnFace(data, "satin8"), (FaceSystem{true, 0}));
    EXPECT_EQ(systemOnFace(data, "sateen8"), (FaceSystem{false, 0}));
    EXPECT_EQ(systemOnFace(data, "plain"), (FaceSystem{false, 0})) << "half and half: the weft";
    EXPECT_FALSE(systemOnFace(data, "nothing").has_value());
    addWarpSystem(data, {"Back", {{kBlack, 1}}});
    addWeftSystem(data, {"Back", {{kBlack, 1}}});
    DoubleCloth structure;
    structure.faceWeave = "satin5";
    structure.backWeave = "sateen5";
    CompoundWeave compound = doubleCloth(structure, 2, 2);
    compound.id = compound.name = "up";
    data.compounds.push_back(compound);
    EXPECT_EQ(systemOnFace(data, "up"), (FaceSystem{true, 0}));
    // With the layers exchanged the second systems lie on top.
    std::swap(compound.at(0, 0), compound.at(1, 1));
    std::swap(compound.at(0, 1), compound.at(1, 0));
    compound.id = compound.name = "down";
    data.compounds.push_back(compound);
    const std::optional<FaceSystem> down = systemOnFace(data, "down");
    ASSERT_TRUE(down.has_value());
    EXPECT_EQ(down->system, 1);
}

} // namespace
} // namespace loom
