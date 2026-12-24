// Drafts from Weaving Information Files.

#include "textile/JacquardExporter.h"
#include "textile/JacquardJob.h"
#include "textile/WeaveTools.h"
#include "textile/WifReader.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <random>
#include <string>

namespace loom {
namespace {

std::string marks(const LiftPlan& plan)
{
    std::string text;
    for (int pick = 0; pick < plan.picks(); ++pick) {
        for (int end = 0; end < plan.ends(); ++end)
            text += plan.isWarpUp(end, pick) ? '1' : '0';
        text += pick + 1 < plan.picks() ? "/" : "";
    }
    return text;
}

/// A 2/2 twill on four shafts, threaded straight, written as another program might.
const std::string kTwill = "; a remark\n[wif]\nVersion=1.1\nSource Program=Other\n[TEXT]\ntitle=Twill; 2/2\n[Weaving]\nShafts=4\nTreadles=4\n"
                           "Rising Shed=yes\n[WARP]\nThreads=4\nColor=2\nUnits=Inches\nSpacing=0.1\n[WEFT]\nThreads=4\nColor=1, 1,2,3\nUnits=decipoints\n"
                           "Spacing=72\n[COLOR PALETTE]\nEntries=2\nForm=RGB\nRange=0,999\n[COLOR TABLE]\n1=999,999,999\n2=999,0,333 ; red\n"
                           "[THREADING]\n1=1\n2=2\n3=3\n4=4\n[TIEUP]\n1=1,2\n2=2,3\n3=3,4\n4=1,4\n[TREADLING]\n1=1\n2=2\n3=3\n4=4\n[WEFT COLORS]\n3=2\n";

std::string replaced(std::string text, const std::string& from, const std::string& to)
{
    const std::size_t at = text.find(from);
    EXPECT_NE(at, std::string::npos) << from;
    return text.replace(at, from.size(), to);
}

TEST(WifReader, ATwillByHand)
{
    const WifDraft draft = readWif(kTwill).value();
    EXPECT_EQ(marks(draft.plan), "1100/0110/0011/1001");
    EXPECT_EQ(draft.title, "Twill; 2/2");
    EXPECT_EQ(draft.program, "Other");
    EXPECT_EQ(draft.shafts, 4);
    EXPECT_EQ(draft.treadles, 4);
    EXPECT_TRUE(draft.notes.empty());
    EXPECT_EQ(draft.warp, std::vector<Rgba8>(4, Rgba8{255, 0, 85, 255})) << "333 of 999 is a third";
    EXPECT_EQ(draft.weft[1], kWhite);
    EXPECT_EQ(draft.weft[2], (Rgba8{255, 0, 85, 255}));
    EXPECT_NEAR(*draft.endsPerCm, 10.0 / 2.54, 1e-9);
    EXPECT_NEAR(*draft.picksPerCm, 10.0 / 2.54, 1e-9) << "72 decipoints are a tenth of an inch";

    // With a falling shed the same treadles press the shafts down.
    EXPECT_EQ(marks(readWif(replaced(kTwill, "Shed=yes", "Shed=false")).value().plan), "0011/1001/1100/0110");
    // Several treadles at once lift the shafts of all of them.
    EXPECT_EQ(marks(readWif(replaced(kTwill, "[TREADLING]\n1=1\n", "[TREADLING]\n1=1,3\n")).value().plan), "1111/0110/0011/1001");
}

TEST(WifReader, NumbersAndRangesOfOtherPrograms)
{
    // Fifteen significant digits, as many programs write them.
    const WifDraft draft = readWif(replaced(kTwill, "Units=Inches\nSpacing=0.1", "Units=centimeters\nSpacing=0.0706666666666667")).value();
    ASSERT_TRUE(draft.endsPerCm.has_value());
    EXPECT_NEAR(*draft.endsPerCm, 14.150943, 1e-5);
    for (const char* spacing : {"Spacing=0.0001", "Spacing=0", "Spacing=wide"}) {
        const WifDraft odd = readWif(replaced(kTwill, "Units=Inches\nSpacing=0.1", "Units=Inches\n" + std::string(spacing))).value();
        EXPECT_FALSE(odd.endsPerCm.has_value()) << spacing;
        EXPECT_EQ(odd.notes.size(), 1U) << "it is said";
        EXPECT_TRUE(designOf(odd).ok());
    }
    // A range that makes no sense counts as the usual one.
    for (const char* range : {"Range=300,200", "Range=255,255", "Range=5"})
        EXPECT_EQ(readWif(replaced(kTwill, "Range=0,999", range)).value().weft[0], kWhite) << range;
    // Naming a treadle twice changes nothing.
    EXPECT_EQ(marks(readWif(replaced(kTwill, "[TREADLING]\n1=1\n", "[TREADLING]\n1=1,1,1\n")).value().plan), "1100/0110/0011/1001");
}

TEST(WifReader, GapsAndLiftPlans)
{
    const std::string text = "[WIF]\r\nVersion=1.1\r\n[WARP]\r\nThreads=5\r\n[WEFT]\r\nThreads=3\r\n[THREADING]\r\n1=1\r\n2=2\r\n4=1,2\r\n"
                             "[LIFTPLAN]\r\n1=1\r\n3=1,2\r\n";
    const WifDraft draft = readWif(text).value();
    EXPECT_EQ(marks(draft.plan), "10010/00000/11010");
    EXPECT_EQ(draft.shafts, 2);
    ASSERT_EQ(draft.notes.size(), 3U) << "empty ends, an end on two shafts, no colours";
    EXPECT_EQ(draft.notes[0].count, 2U);
    EXPECT_FALSE(draft.endsPerCm.has_value());
}

TEST(WifReader, ReadsWhatIsExported)
{
    std::mt19937 random(5);
    std::string text;
    for (int pick = 0; pick < 11; ++pick) {
        for (int end = 0; end < 13; ++end)
            text += random() % 2 == 0 ? '1' : '0';
        text += pick < 10 ? "/" : "";
    }
    DocumentState state = DocumentState::create({13, 11}, kTransparent);
    TextileData data;
    data.weaves.push_back({"w", "Test", Weave::fromText(text).value()});
    data.groundWeave = "w";
    data.warp = {{kBlack, 2}, {Rgba8{10, 200, 30, 255}, 1}};
    data.endsPerCm = 24.0;
    const JacquardJob job = prepareJacquard(state, data).value();
    for (const char* lifting : {"tieUp", "liftPlan"}) {
        std::string file;
        const JacquardExporter* exporter = jacquardExporters().find("lift.wif");
        const ParamSet settings = validate(exporter->parameters(), ParamSet{{"lifting", std::string(lifting)}}).value();
        ASSERT_TRUE(exporter->write(job, settings, [&](std::string_view part) { file += part; return true; }, {}).ok());
        const WifDraft draft = readWif(file).value();
        EXPECT_EQ(marks(draft.plan), marks(job.plan)) << lifting;
        EXPECT_EQ(draft.warp, warpThreadColors(data, 13));
        EXPECT_NEAR(*draft.endsPerCm, 24.0, 0.001);
        EXPECT_TRUE(draft.notes.empty());

        // As a design it weaves the same cloth again.
        const WifDesign design = designOf(draft).value();
        EXPECT_EQ(design.state.size, (Size{13, 11}));
        const WovenPlan again = buildLiftPlan(design.state, design.data).value();
        EXPECT_EQ(marks(again.plan), marks(job.plan));
        EXPECT_EQ(warpThreadColors(design.data, 13), draft.warp);
        EXPECT_NEAR(design.state.properties.pixelsPerInchX, 24.0 * 2.54, 0.01);
    }
}

TEST(WifReader, FindsTheSmallestRepeat)
{
    const auto planOf = [](const std::string& draft, Size size) {
        const Weave weave = Weave::fromText(draft).value();
        DocumentState state = DocumentState::create(size, kTransparent);
        TextileData data;
        data.weaves.push_back({"w", "Test", weave});
        data.groundWeave = "w";
        return buildLiftPlan(state, data).value().plan;
    };
    EXPECT_EQ(repeatOf(planOf("1100/0110/0011/1001", {18, 40}))->toText(), "1100/0110/0011/1001") << "also if the last repeat is cut";
    EXPECT_EQ(repeatOf(planOf("1", {30, 30}))->toText(), "1");
    // Something that is there once is the repeat itself.
    EXPECT_EQ(repeatOf(planOf("110/010", {3, 2}))->toText(), "110/010");
}

TEST(WifReader, UntrustedFiles)
{
    for (const std::string& bad : {std::string(), std::string("[THREADING]\n1=1\n"), std::string("[WIF]\n"), std::string("[WIF]\n[THREADING]\n1=1\n"),
                                   std::string("[WIF]\n[THREADING]\n1=1\n[TREADLING]\n1=1\n"),
                                   std::string("[WIF]\n[THREADING]\n2000000000=1\n[LIFTPLAN]\n1=1\n"),
                                   std::string("[WIF]\n[THREADING]\n1=99999999\n[LIFTPLAN]\n1=1\n"),
                                   std::string("[WIF]\n[THREADING]\n1=0\n[LIFTPLAN]\n1=0\n"), std::string("\x89PNG\r\n\x1a\n\0\0", 10)})
        EXPECT_FALSE(readWif(bad).ok()) << bad;
    // Nonsense in between is left out; nothing crashes.
    std::mt19937 random(9);
    for (int round = 0; round < 400; ++round) {
        std::string text = kTwill;
        for (int i = 0; i < 12; ++i)
            text[random() % text.size()] = static_cast<char>(random() % 256);
        if (const Result<WifDraft> draft = readWif(text)) {
            EXPECT_EQ(draft.value().warp.size(), static_cast<std::size_t>(draft.value().plan.ends()));
            (void)repeatOf(draft.value().plan);
            (void)designOf(draft.value());
        }
    }
}

} // namespace
} // namespace loom
