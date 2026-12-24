#include "production/Json.h"
#include "production/ProductionAnalysis.h"
#include "production/ProductionData.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

using namespace loom;
using namespace loom::production;

namespace {

constexpr Rgba8 kRed{200, 30, 40, 255};
constexpr Rgba8 kBlue{20, 60, 180, 255};
constexpr Rgba8 kGold{220, 180, 40, 255};

/// 1000 x 500 pixels of 1 x 0.5 mm, so 1 m x 0.25 m: half red, 30 % blue, 20 % gold.
DocumentState design()
{
    DocumentState state = DocumentState::create({1000, 500}, kRed);
    for (int y = 0; y < 500; ++y) {
        state.layers[0].pixels.fillSpan(y, 500, 800, kBlue);
        state.layers[0].pixels.fillSpan(y, 800, 1000, kGold);
    }
    state.properties = {25.4, 50.8, LengthUnit::Millimeter};
    return state;
}

Measurement measured(const DocumentState& state)
{
    Result<Measurement> result = measureDesign(state);
    EXPECT_TRUE(result.ok());
    return result.value();
}

/// A complete description of a pile carpet.
ProductionData carpet()
{
    ProductionData data;
    data.construction = Construction::PileCarpet;
    data.yarns = {{1, "Wool", 2.0, DensityUnit::Nm, 10.0}, {2, "Cotton", 300.0, DensityUnit::Tex, 4.0}};
    data.assign(kRed, 1);
    data.assign(kBlue, 1);
    data.assign(kGold, kNoYarn);
    data.tuftDensity = 25.0;
    data.tuftUnit = AreaDensityUnit::PerSquareCentimetre;
    data.pileHeight = 10.0;
    data.backLength = 3.0;
    data.warpDensity = 5.0;
    data.warpCrimp = 4.0;
    data.warpYarn = 2;
    data.waste = 5.0;
    data.pieces = 4.0;
    data.currency = "EUR";
    data.notes = "Çözgü ipliği \"özel\"\nline 2";
    return data;
}

TEST(YarnDensity, ConvertsEveryUnitToTex)
{
    EXPECT_DOUBLE_EQ(toTex(300, DensityUnit::Tex), 300.0);
    EXPECT_DOUBLE_EQ(toTex(1670, DensityUnit::Dtex), 167.0);
    EXPECT_DOUBLE_EQ(toTex(900, DensityUnit::Denier), 100.0);
    EXPECT_DOUBLE_EQ(toTex(2.5, DensityUnit::Nm), 400.0);
    EXPECT_NEAR(toTex(1, DensityUnit::Ne), 590.5412, 1e-4);
    EXPECT_NEAR(toTex(20, DensityUnit::Ne), 29.52706, 1e-5);
    for (const DensityUnit unit : {DensityUnit::Tex, DensityUnit::Dtex, DensityUnit::Denier, DensityUnit::Nm, DensityUnit::Ne})
        EXPECT_NEAR(fromTex(toTex(37.0, unit), unit), 37.0, 1e-10);
}

TEST(YarnDensity, AreaUnitsReferToSquareMetres)
{
    EXPECT_DOUBLE_EQ(perSquareMetre(AreaDensityUnit::PerSquareDecimetre), 100.0);
    EXPECT_DOUBLE_EQ(perSquareMetre(AreaDensityUnit::PerSquareCentimetre), 10000.0);
    EXPECT_NEAR(perSquareMetre(AreaDensityUnit::PerSquareInch), 1550.0031, 1e-4);
}

TEST(ProductionMeasurement, CountsColoursWithoutTheirOpacity)
{
    DocumentState state = DocumentState::create({10, 10}, kTransparent);
    state.layers[0].pixels.fillSpan(0, 0, 10, kRed);
    state.layers[0].pixels.fillSpan(1, 0, 5, {kRed.r, kRed.g, kRed.b, 100});
    state.layers[0].pixels.fillSpan(2, 0, 8, kBlue);
    state.palette.entries = {{kBlue, "Sky"}};
    const Measurement result = measured(state);
    const std::vector<MeasuredColor> expected{{kRed, "", 15}, {kBlue, "Sky", 8}};
    EXPECT_EQ(result.colors, expected);
    EXPECT_EQ(result.transparent, 77u);
    EXPECT_EQ(result.semiTransparent, 5u);
    EXPECT_EQ(result.distinctColors, 2u);
}

TEST(ProductionMeasurement, JoinsTheRarestOfTooManyColours)
{
    DocumentState state = DocumentState::create({300, 2}, kRed);
    for (int x = 0; x < 300; ++x)
        state.layers[0].pixels.fillSpan(1, x, x + 1, {static_cast<std::uint8_t>(x % 256), static_cast<std::uint8_t>(x / 256), 0, 255});
    const Measurement result = measured(state);
    EXPECT_EQ(result.colors.size(), kMaxProductionColors);
    EXPECT_EQ(result.distinctColors, 301u);
    EXPECT_EQ(result.colors[0].pixels, 300u);
    EXPECT_EQ(result.otherPixels, 45u);
    const ProductionResult analysis = analyzeProduction(result, carpet());
    ASSERT_EQ(analysis.colors.size(), kMaxProductionColors + 1);
    EXPECT_TRUE(analysis.colors.back().others);
    EXPECT_DOUBLE_EQ(analysis.colors.back().share, 45.0 / 600.0);
    EXPECT_FALSE(analysis.mass.available());
}

TEST(ProductionAnalysis, MatchesACalculationByHand)
{
    const ProductionResult r = analyzeProduction(measured(design()), carpet());
    EXPECT_EQ(r.width.kind, ValueKind::Measured);
    EXPECT_NEAR(r.width.value, 1000.0, 1e-9);
    EXPECT_NEAR(r.height.value, 250.0, 1e-9);
    EXPECT_NEAR(r.area.value, 0.25, 1e-12);
    EXPECT_EQ(r.area.formula, "1 m × 0.25 m = 0.25 m²");

    EXPECT_EQ(r.tuftsPerArea.kind, ValueKind::Entered);
    EXPECT_NEAR(r.tuftsPerArea.value, 250000.0, 1e-6);
    EXPECT_NEAR(r.tufts.value, 62500.0, 1e-6);
    EXPECT_EQ(r.lengthPerTuft.kind, ValueKind::Calculated);
    EXPECT_EQ(r.lengthPerTuft.formula, "2 × 10 mm + 3 mm = 23 mm");
    EXPECT_NEAR(r.lengthPerArea.value, 5750.0, 1e-6);
    EXPECT_NEAR(r.warpLength.value, 130.0, 1e-9); // 5 x 100 x 0.25 x 1.04
    EXPECT_FALSE(r.weftLength.available());

    ASSERT_EQ(r.colors.size(), 3u);
    EXPECT_EQ(r.colors[0].color, kRed);
    EXPECT_NEAR(r.colors[0].area.value, 0.125, 1e-12);
    EXPECT_NEAR(r.colors[0].length.value, 718.75, 1e-9);
    EXPECT_EQ(r.colors[0].length.formula, "50 % × 0.25 m² × 5750 m/m² = 718.75 m");
    EXPECT_NEAR(r.colors[0].mass.value, 359.375, 1e-9); // 500 tex
    EXPECT_NEAR(r.colors[1].length.value, 431.25, 1e-9);
    EXPECT_NEAR(r.colors[1].mass.value, 215.625, 1e-9);
    EXPECT_EQ(r.colors[2].mass.value, 0.0); // the ground shows
    EXPECT_TRUE(r.colors[2].mass.available());

    ASSERT_EQ(r.yarns.size(), 2u);
    EXPECT_EQ(r.yarns[0].colors, (std::vector<std::size_t>{0, 1}));
    EXPECT_NEAR(r.yarns[0].length.value, 1150.0, 1e-9);
    EXPECT_NEAR(r.yarns[0].mass.value, 575.0, 1e-9);
    EXPECT_NEAR(r.yarns[0].orderLength.value, 4830.0, 1e-9);
    EXPECT_NEAR(r.yarns[0].orderMass.value, 2.415, 1e-12);
    EXPECT_NEAR(r.yarns[0].cost.value, 24.15, 1e-10);
    EXPECT_NEAR(r.yarns[1].mass.value, 39.0, 1e-10); // 130 m x 300 tex
    EXPECT_NEAR(r.yarns[1].cost.value, 0.6552, 1e-10);

    EXPECT_NEAR(r.faceMass.value, 575.0, 1e-9);
    EXPECT_NEAR(r.mass.value, 614.0, 1e-9);
    EXPECT_NEAR(r.massPerArea.value, 2456.0, 1e-8);
    EXPECT_NEAR(r.orderMass.value, 2.5788, 1e-12);
    EXPECT_NEAR(r.cost.value, 24.8052, 1e-10);
    EXPECT_EQ(r.cost.unit, "EUR");
    EXPECT_TRUE(r.warnings.empty());
}

TEST(ProductionAnalysis, TakesTuftsFromThePixels)
{
    ProductionData data = carpet();
    data.tuftSource = TuftSource::Pixels;
    const ProductionResult r = analyzeProduction(measured(design()), data);
    EXPECT_EQ(r.tuftsPerArea.kind, ValueKind::Calculated);
    EXPECT_NEAR(r.tuftsPerArea.value, 1000.0 * 2000.0, 1e-3);
    EXPECT_NEAR(r.tufts.value, 500000.0, 1e-3); // one per pixel
}

TEST(ProductionAnalysis, NeverGuessesMissingValues)
{
    const Measurement m = measured(design());
    const ProductionResult empty = analyzeProduction(m, {});
    for (const Quantity* q : {&empty.tuftsPerArea, &empty.tufts, &empty.lengthPerTuft, &empty.lengthPerArea, &empty.warpLength,
                              &empty.weftLength, &empty.faceMass, &empty.mass, &empty.massPerArea, &empty.orderMass, &empty.cost,
                              &empty.colors[0].length, &empty.colors[0].mass}) {
        EXPECT_FALSE(q->available());
        EXPECT_FALSE(q->missing.empty());
        EXPECT_EQ(q->value, 0.0);
    }
    EXPECT_EQ(empty.lengthPerTuft.missing,
              (std::vector<std::string>{"enter the pile height", "enter the yarn length in the back"}));
    EXPECT_EQ(empty.warnings, (std::vector<Message>{{"Colours without a yarn: %1.", "3"}}));

    ProductionData data = carpet();
    data.waste.reset();
    ProductionResult r = analyzeProduction(m, data);
    EXPECT_TRUE(r.mass.available());
    EXPECT_FALSE(r.orderMass.available());
    EXPECT_EQ(r.orderMass.missing, (std::vector<std::string>{"enter the waste percentage"}));

    data = carpet();
    data.yarns[0].density.reset();
    r = analyzeProduction(m, data);
    EXPECT_TRUE(r.yarns[0].length.available());
    EXPECT_FALSE(r.yarns[0].mass.available());
    EXPECT_FALSE(r.mass.available());
    EXPECT_TRUE(r.yarns[1].mass.available());
}

TEST(ProductionAnalysis, OneUnassignedColourKeepsTheTotalsOpen)
{
    ProductionData data = carpet();
    data.assign(kGold, std::nullopt);
    const ProductionResult r = analyzeProduction(measured(design()), data);
    EXPECT_FALSE(r.colors[2].mass.available());
    EXPECT_FALSE(r.faceMass.available());
    EXPECT_FALSE(r.mass.available());
    EXPECT_FALSE(r.cost.available());
    EXPECT_TRUE(r.yarns[0].orderMass.available());
}

TEST(ProductionAnalysis, FlatWovenNeedsAYarnLengthPerArea)
{
    ProductionData data = carpet();
    data.construction = Construction::FlatWoven;
    ProductionResult r = analyzeProduction(measured(design()), data);
    EXPECT_FALSE(r.tufts.available());
    EXPECT_FALSE(r.lengthPerArea.available());
    data.lengthMethod = LengthMethod::PerArea;
    data.lengthPerArea = 1200.0;
    r = analyzeProduction(measured(design()), data);
    EXPECT_EQ(r.lengthPerArea.kind, ValueKind::Entered);
    EXPECT_NEAR(r.colors[0].length.value, 150.0, 1e-9);
}

TEST(ProductionAnalysis, UnusedYarnIsReportedAndDoesNotBlockTotals)
{
    ProductionData data = carpet();
    data.yarns.push_back({3, "Silk", {}, DensityUnit::Tex, {}});
    const ProductionResult r = analyzeProduction(measured(design()), data);
    EXPECT_TRUE(r.cost.available());
    EXPECT_EQ(r.warnings, (std::vector<Message>{{"Nothing uses the yarn “%1”.", "Silk"}}));
}

TEST(ProductionAnalysis, FormulasUseTheWantedDecimalPoint)
{
    const ProductionResult r = analyzeProduction(measured(design()), carpet(), ",");
    EXPECT_EQ(r.area.formula, "1 m × 0,25 m = 0,25 m²");
}

TEST(ProductionAnalysis, NumbersAreShort)
{
    EXPECT_EQ(shortNumber(0.0), "0");
    EXPECT_EQ(shortNumber(-0.00000000000001), "0");
    EXPECT_EQ(shortNumber(1.0 / 3.0), "0.333333");
    EXPECT_EQ(shortNumber(0.001234567), "0.00123457");
    EXPECT_EQ(shortNumber(1234.56789), "1234.568");
    EXPECT_EQ(shortNumber(100.0), "100");
    EXPECT_EQ(shortNumber(123456789.0), "123456789");
}

TEST(ProductionData, SurvivesStorage)
{
    ProductionData data = carpet();
    data.lengthPerTuft = 0.1;
    data.tuftSource = TuftSource::Pixels;
    data.lengthMethod = LengthMethod::PerTuft;
    const Result<ProductionData> read = fromJson(toJson(data));
    ASSERT_TRUE(read.ok());
    EXPECT_EQ(read.value(), data);

    DocumentState state = design();
    setProductionData(state, data);
    EXPECT_EQ(productionData(state).value(), data);
    setProductionData(state, {});
    EXPECT_TRUE(state.extensions.empty());
    EXPECT_EQ(productionData(state).value(), ProductionData{});
}

TEST(ProductionData, IgnoresNonsenseInFiles)
{
    const Result<ProductionData> read = fromJson(R"({"version":1,"construction":"brick","pileHeight":-5,"waste":"7",
        "pieces":2.5,"backLength":4,"yarns":[{"id":1,"name":"A","density":0,"pricePerKg":-1},{"id":1,"name":"B"},
        {"id":0},{"id":1.5},{"id":4294967295},7],"colors":[{"color":"#102030","yarn":1},{"color":"#102030","yarn":"none"},
        {"color":"red","yarn":1},{"color":"#112233","yarn":9}],"warpYarn":9,"weftYarn":1,"unknown":[[[]]]})");
    ASSERT_TRUE(read.ok());
    const ProductionData& data = read.value();
    EXPECT_EQ(data.construction, Construction::Unspecified);
    EXPECT_FALSE(data.pileHeight || data.waste || data.pieces);
    EXPECT_EQ(data.backLength, 4.0);
    EXPECT_EQ(data.yarns, (std::vector<Yarn>{{1, "A", {}, DensityUnit::Tex, {}}}));
    EXPECT_EQ(data.assignments, (std::vector<YarnAssignment>{{{0x10, 0x20, 0x30, 255}, 1}}));
    EXPECT_EQ(data.warpYarn, kNoChoice);
    EXPECT_EQ(data.weftYarn, 1u);
}

TEST(ProductionData, RefusesWhatItCannotRead)
{
    EXPECT_EQ(fromJson("").error().code, ErrorCode::CorruptData);
    EXPECT_EQ(fromJson("{\"version\":1").error().code, ErrorCode::CorruptData);
    EXPECT_EQ(fromJson("{}").error().code, ErrorCode::CorruptData);
    EXPECT_EQ(fromJson("{\"version\":2}").error().code, ErrorCode::UnsupportedVersion);
    EXPECT_TRUE(fromJson("{\"version\":1.5}").ok());
}

TEST(ProductionData, RemovingAYarnRemovesItsUses)
{
    ProductionData data = carpet();
    data.warpYarn = 1;
    data.removeYarn(1);
    EXPECT_FALSE(data.yarnFor(kRed));
    EXPECT_EQ(data.yarnFor(kGold), kNoYarn);
    EXPECT_EQ(data.warpYarn, kNoChoice);
    EXPECT_EQ(data.nextYarnId(), 3u);
}

TEST(ProductionData, ProfileKeepsTheOrderAndMatchesYarnsByName)
{
    ProductionData current;
    current.yarns = {{7, "Wool", {}, DensityUnit::Tex, {}}, {8, "Gone", {}, DensityUnit::Tex, {}}};
    current.assign({1, 2, 3, 255}, 7);
    current.assign({4, 5, 6, 255}, 8);
    current.assign(kRed, 8);
    current.pieces = 12.0;
    current.notes = "Order 9";
    const ProductionData result = withProfile(current, carpet());
    EXPECT_EQ(result.pieces, 12.0);
    EXPECT_EQ(result.notes, "Order 9");
    EXPECT_EQ(result.pileHeight, 10.0);
    EXPECT_EQ(result.yarnFor({1, 2, 3, 255}), 1u);
    EXPECT_FALSE(result.yarnFor({4, 5, 6, 255}));
    EXPECT_EQ(result.yarnFor(kRed), 1u);
}

TEST(ProductionData, LimitsTextBetweenCharacters)
{
    EXPECT_EQ(limited("şış", 3), "ş");
    EXPECT_EQ(limited("abc", 3), "abc");
}

TEST(ProductionJson, ParsesEscapesAndRejectsBrokenText)
{
    const Result<JsonValue> value = JsonValue::parse(R"({"a":"\u0130\ud83d\ude00\n\"","b":[1,-2.5e2,true,null]})");
    ASSERT_TRUE(value.ok());
    EXPECT_EQ(value.value()["a"].string(), "İ😀\n\"");
    ASSERT_EQ(value.value()["b"].array().size(), 4u);
    EXPECT_EQ(value.value()["b"].array()[1].number(), -250.0);
    for (const char* bad : {"{", "[1,]", "{\"a\"}", "\"\\ud800\"", "\"\\x\"", "1 2", "nul", "--1", "\"a\nb\"", "1e999"})
        EXPECT_FALSE(JsonValue::parse(bad).ok()) << bad;
    EXPECT_FALSE(JsonValue::parse(std::string(100000, '[')).ok());
    EXPECT_FALSE(JsonValue::parse(std::string((4u << 20) + 1, ' ')).ok());
}

TEST(ProductionJson, WritesNumbersThatReadBackTheSame)
{
    EXPECT_EQ(numberText(0.1), "0.1");
    EXPECT_EQ(numberText(12.0), "12");
    const double third = 1.0 / 3.0;
    EXPECT_EQ(JsonValue::parse(numberText(third)).value().number(), third);
}

TEST(ProductionCsv, GivesKindsAndCannotStartAFormula)
{
    ProductionData data = carpet();
    data.yarns[0].name = "=HYPERLINK(\"x\")";
    data.pieces.reset();
    const Measurement m = measured(design());
    const std::string csv = productionCsv(m, data, analyzeProduction(m, data));
    EXPECT_EQ(csv.substr(0, 3), "\xEF\xBB\xBF");
    EXPECT_NE(csv.find("construction,,yarn per tuft,23,mm,Calculated estimate,2 × 10 mm + 3 mm = 23 mm\r\n"), std::string::npos);
    EXPECT_NE(csv.find("yarn,\"'=HYPERLINK(\"\"x\"\")\",mass to order,,kg,Not available,enter the number of pieces\r\n"),
              std::string::npos);
    EXPECT_NE(csv.find("colour,#C81E28,share,50,%,Measured from the design,250000 px ÷ 500000 px\r\n"), std::string::npos);
}

} // namespace
