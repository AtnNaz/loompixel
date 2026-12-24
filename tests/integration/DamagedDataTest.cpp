// Stored weaving data that somebody or something has changed: it must be refused or
// read, but never crash, hang or give data that the rest of the program cannot bear.

#include "production/PileStorage.h"
#include "production/ProductionAnalysis.h"
#include "textile/HarnessLift.h"
#include "textile/JacquardJob.h"
#include "textile/PileCarpet.h"
#include "textile/TextileJson.h"
#include "textile/YarnFiles.h"

#include <gtest/gtest.h>

#include <functional>
#include <random>
#include <string>

using namespace loom;

namespace {

/// Changes digits, letters and pieces in ways that often stay valid JSON.
std::string damaged(std::string text, std::mt19937& random)
{
    static const std::string kNumbers[] = {"0", "-1", "1", "7", "65536", "2147483647", "99999999999", "1e308", "0.5", "null", "[]", "\"x\""};
    const int changes = 1 + static_cast<int>(random() % 3);
    for (int i = 0; i < changes && !text.empty(); ++i) {
        const std::size_t at = random() % text.size();
        switch (random() % 4) {
        case 0: { // another number in place of one
            const std::size_t begin = text.find_first_of("0123456789", at);
            if (begin == std::string::npos)
                break;
            const std::size_t end = text.find_first_not_of("0123456789.", begin);
            text.replace(begin, (end == std::string::npos ? text.size() : end) - begin, kNumbers[random() % std::size(kNumbers)]);
            break;
        }
        case 1: text[at] = static_cast<char>(32 + random() % 95); break;
        case 2: text.erase(at, 1 + random() % 12); break;
        default: text.insert(at, text.substr(random() % text.size(), 1 + random() % 40)); break;
        }
    }
    return text;
}

DocumentState design()
{
    DocumentState state = DocumentState::create({24, 18}, kWhite);
    for (int y = 4; y < 12; ++y)
        state.layers[0].pixels.fillSpan(y, 3, 17, {200, 20, 30, 255});
    return state;
}

int accepted(const std::string& text, unsigned seed, const std::function<bool(const std::string&)>& use)
{
    std::mt19937 random(seed);
    int count = 0;
    for (int round = 0; round < 1500; ++round)
        count += use(damaged(text, random)) ? 1 : 0;
    return count;
}

} // namespace

TEST(DamagedData, Weaving)
{
    const DocumentState state = design();
    TextileData data = defaultTextileData(state);
    addWarpSystem(data, {"Back", {{kBlack, 2}, {kWhite, 1}}});
    addWeftSystem(data, {"Back", {{kBlack, 1}}});
    CompoundWeave compound = doubleCloth({}, 2, 2);
    compound.id = compound.name = "c";
    data.compounds.push_back(compound);
    data.weaves.push_back({"own", "Own", Weave::fromText("110/011/101").value()});
    data.assign({200, 20, 30, 255}, "c");
    data.yarnRules = {{{200, 20, 30, 255}, false, 1, kBlack}};
    data.bindings = {{3, 4, true}, {5, 6, false}};
    data.bindingsSize = {24 * data.threadsPerPixelX(), 18 * data.threadsPerPixelY()};
    HarnessPlan harness;
    harness.name = "Plan";
    harness.sections = {{HarnessSection::Kind::Pointed, 0, 12, 2, false, false, "", "plain"}, {HarnessSection::Kind::Manual, 0, 1, 1, false, false, "1-9 3x2 0", "plain"}};
    harness.reserved = {{"Selector", ReservedHooks::Content::WeftColor, 12, 2, "plain", kBlack}};
    data.harness = harness;
    ASSERT_TRUE(checkTextileData(data).ok());
    const int count = accepted(writeTextileData(data), 1, [&](const std::string& text) {
        const Result<TextileData> read = readTextileData(text);
        // Sizes that would only cost time are left out here.
        if (!read || read.value().threadsPerPixelX() > 24 || read.value().threadsPerPixelY() > 24)
            return read.ok();
        const Result<JacquardJob> job = prepareJacquard(state, read.value());
        if (job && read.value().harness)
            (void)hookPlan(job.value().plan, *read.value().harness, read.value());
        return true;
    });
    EXPECT_GT(count, 100) << "otherwise the test tries nothing";
}

TEST(DamagedData, FramesOfACarpet)
{
    DocumentState state = design();
    PileCarpet carpet;
    carpet.frames = {{"One", {{kWhite, 1}}}, {"Two", {{{200, 20, 30, 255}, 3}, {kBlack, 2}}}};
    carpet.setRule({kWhite, kWhite, 0, PileKind::Loop, 7.0});
    carpet.deadCrimp = 3.0;
    const int count = accepted(production::pileToJson(carpet), 2, [&](const std::string& text) {
        const Result<PileCarpet> read = production::pileFromJson(text);
        if (!read)
            return false;
        state.extensions[production::kPileExtension] = text;
        const Result<production::Measurement> measured = production::measureDesign(state);
        EXPECT_TRUE(measured.ok());
        if (const Result<PilePlan> plan = PilePlan::build(state, read.value()))
            (void)checkPile(read.value(), plan.value());
        return true;
    });
    EXPECT_GT(count, 100);
}

TEST(DamagedData, Yarns)
{
    YarnSet set;
    const YarnSample yarn{"1", "Wool", "wool", 4.5, YarnCountUnit::Nm, 200.0, YarnTwist::Z, 0.5, kBlack, YarnTexture{2, 2, 1.5, {kBlack, kWhite, kWhite, kBlack}}};
    set.link(kBlack, &yarn, true);
    const int count = accepted(writeYarnSet(set), 3, [](const std::string& text) {
        const Result<YarnSet> read = readYarnSet(text);
        if (read)
            EXPECT_TRUE(checkYarnSet(read.value()).ok());
        return read.ok();
    });
    EXPECT_GT(count, 50);
}
