#include "document/Document.h"

#include <gtest/gtest.h>

#include <string>

#include <vector>

using namespace loom;

namespace {

constexpr Rgba8 kRed{200, 10, 20, 255};

class Recorder final : public DocumentObserver {
public:
    void documentChanged(const DocumentChange& change) override { changes.push_back(change); }
    std::vector<DocumentChange> changes;
};

bool drawLine(Document& document, int y, Rgba8 color)
{
    const auto edit = document.beginPixelEdit(document.state().activeLayer, "Line");
    edit->fillSpan(y, 0, document.size().width, color);
    return edit->commit();
}

Rgba8 pixel(const Document& document, int x, int y) { return document.activeLayer()->pixels.pixel(x, y); }

} // namespace

TEST(Document, GoesToAnyStep)
{
    Document document(DocumentState::create({4, 4}, kWhite));
    const auto width = [&] { return document.state().properties.pixelsPerInchX; };
    for (const double density : {10.0, 20.0, 30.0}) {
        DesignProperties properties = document.state().properties;
        properties.pixelsPerInchX = density;
        ASSERT_TRUE(document.setProperties(properties, "Density " + std::to_string(static_cast<int>(density))));
    }
    document.markSaved(document.stateId());
    const UndoStack& history = document.history();
    ASSERT_EQ(history.count(), 3U);
    EXPECT_EQ(history.name(1), "Density 20");
    EXPECT_EQ(history.stateAt(3), document.savedState());

    struct Counter final : DocumentObserver {
        int calls = 0;
        void documentChanged(const DocumentChange& change) override { calls += change.properties && change.history ? 1 : 100; }
    } counter;
    document.addObserver(&counter);
    EXPECT_TRUE(document.goToStep(1));
    EXPECT_EQ(counter.calls, 1);
    document.removeObserver(&counter);
    EXPECT_EQ(width(), 10.0);
    EXPECT_TRUE(document.isModified());
    EXPECT_TRUE(document.goToStep(3));
    EXPECT_EQ(width(), 30.0);
    EXPECT_FALSE(document.isModified());
    EXPECT_TRUE(document.goToStep(0));
    EXPECT_EQ(width(), DesignProperties{}.pixelsPerInchX);
    EXPECT_TRUE(document.goToStep(0));
    EXPECT_FALSE(document.goToStep(4));
    document.setLocked(true);
    EXPECT_FALSE(document.goToStep(2));
    EXPECT_EQ(history.position(), 0U);
}

TEST(Document, UndoAndRedoRestorePixelsExactly)
{
    Document document(DocumentState::create({300, 300}, kWhite));
    EXPECT_FALSE(document.canUndo());
    ASSERT_TRUE(drawLine(document, 130, kRed));
    EXPECT_EQ(pixel(document, 299, 130), kRed);
    EXPECT_EQ(document.undoName(), "Line");
    ASSERT_TRUE(document.undo());
    EXPECT_EQ(pixel(document, 299, 130), kWhite);
    EXPECT_FALSE(document.undo());
    ASSERT_TRUE(document.redo());
    EXPECT_EQ(pixel(document, 299, 130), kRed);
    EXPECT_FALSE(document.redo());
}

TEST(Document, EditThatChangesNothingLeavesNoHistory)
{
    Document document(DocumentState::create({64, 64}, kWhite));
    EXPECT_FALSE(drawLine(document, 3, kWhite));
    EXPECT_FALSE(document.canUndo());
    EXPECT_FALSE(document.isModified());
}

TEST(Document, DroppedEditIsRolledBack)
{
    Document document(DocumentState::create({64, 64}, kWhite));
    Recorder recorder;
    document.addObserver(&recorder);
    {
        const auto edit = document.beginPixelEdit(1, "Dropped");
        edit->fillSpan(2, 5, 9, kRed);
        edit->flush();
        EXPECT_EQ(pixel(document, 5, 2), kRed);
    }
    EXPECT_EQ(pixel(document, 5, 2), kWhite);
    EXPECT_FALSE(document.isEditing());
    ASSERT_EQ(recorder.changes.size(), 2u);
    EXPECT_EQ(recorder.changes.back().pixels, (Rect{5, 2, 4, 1}));
    document.removeObserver(&recorder);
}

TEST(Document, RefusesOtherChangesDuringAnEdit)
{
    Document document(DocumentState::create({64, 64}, kWhite));
    ASSERT_TRUE(drawLine(document, 1, kRed));
    const auto edit = document.beginPixelEdit(1, "Open");
    ASSERT_TRUE(edit);
    EXPECT_FALSE(document.beginPixelEdit(1, "Second"));
    EXPECT_FALSE(document.canUndo());
    EXPECT_FALSE(document.undo());
    EXPECT_FALSE(document.resizeCanvas({10, 10}, {}));
    EXPECT_FALSE(document.setPalette({}, "Palette"));
}

TEST(Document, HiddenAndLockedLayersCannotBeEdited)
{
    DocumentState state = DocumentState::create({64, 64}, kWhite);
    state.layers[0].locked = true;
    EXPECT_FALSE(Document(state).beginPixelEdit(1, "x"));
    state.layers[0].locked = false;
    state.layers[0].visible = false;
    EXPECT_FALSE(Document(state).beginPixelEdit(1, "x"));
    EXPECT_FALSE(Document(state).beginPixelEdit(99, "x"));
}

TEST(Document, ModifiedStateFollowsTheSavedState)
{
    Document document(DocumentState::create({64, 64}, kWhite));
    drawLine(document, 1, kRed);
    EXPECT_TRUE(document.isModified());
    const auto saved = document.stateId();
    drawLine(document, 2, kRed); // edit made while the save is running
    document.markSaved(saved);
    EXPECT_TRUE(document.isModified());
    document.undo();
    EXPECT_FALSE(document.isModified());
    document.undo();
    EXPECT_TRUE(document.isModified());
    drawLine(document, 5, kRed); // the saved state is no longer reachable
    EXPECT_TRUE(document.isModified());
}

TEST(Document, HistoryIsBoundedByMemory)
{
    // Every edit keeps one tile from before and one from after.
    Document document(DocumentState::create({128, 128}, kWhite), 10 * kTileBytes);
    for (int y = 0; y < 50; ++y)
        ASSERT_TRUE(drawLine(document, y, kRed));
    int undone = 0;
    while (document.undo())
        ++undone;
    EXPECT_GE(undone, 1);
    EXPECT_LE(undone, 5);
    EXPECT_EQ(pixel(document, 0, 0), kRed);
    EXPECT_EQ(pixel(document, 0, 49), kWhite);
    EXPECT_TRUE(document.isModified()) << "the original state was dropped from the history";
}

TEST(Document, CanvasResizeIsUndoable)
{
    Document document(DocumentState::create({200, 200}, kWhite));
    drawLine(document, 199, kRed);
    ASSERT_TRUE(document.resizeCanvas({100, 100}, {0, 0}));
    EXPECT_EQ(document.size(), (Size{100, 100}));
    EXPECT_EQ(document.activeLayer()->pixels.size(), (Size{100, 100}));
    ASSERT_TRUE(document.undo());
    EXPECT_EQ(document.size(), (Size{200, 200}));
    EXPECT_EQ(pixel(document, 5, 199), kRed);
    ASSERT_TRUE(document.undo()) << "older edits still apply";
    EXPECT_EQ(pixel(document, 5, 199), kWhite);
    ASSERT_TRUE(document.redo());
    ASSERT_TRUE(document.redo());
    EXPECT_EQ(document.size(), (Size{100, 100}));
}

TEST(Document, EnlargingALargeDesignKeepsTheHistory)
{
    // 64 distinct tiles against a limit of 32.
    DocumentState state = DocumentState::create({1024, 1024}, kWhite);
    for (int y = 0; y < 1024; y += kTileSize) {
        for (int x = 0; x < 1024; x += kTileSize)
            state.layers[0].pixels.setPixel(x, y, kRed);
    }
    Document document(state, 32 * kTileBytes);
    const auto dot = [&](int y) {
        const auto edit = document.beginPixelEdit(1, "Dot");
        edit->fillSpan(y, 5, 6, kRed);
        return edit->commit();
    };
    ASSERT_TRUE(dot(10));
    ASSERT_TRUE(document.resizeCanvas({1280, 1280}, {0, 0}));
    ASSERT_TRUE(dot(20));
    int undone = 0;
    while (document.undo())
        ++undone;
    EXPECT_EQ(undone, 3);
    EXPECT_EQ(document.size(), (Size{1024, 1024}));
}

TEST(Document, RejectsInvalidValues)
{
    Document document(DocumentState::create({200, 200}, kWhite));
    EXPECT_FALSE(document.resizeCanvas({0, 10}, {}));
    EXPECT_FALSE(document.resizeCanvas({kMaxCanvasDimension + 1, 10}, {}));
    EXPECT_FALSE(document.resizeCanvas({200, 200}, {}));
    EXPECT_TRUE(fitsTileBudget({kMaxCanvasDimension, kMaxCanvasDimension}, 256));
    EXPECT_FALSE(fitsTileBudget({kMaxCanvasDimension, kMaxCanvasDimension}, 257));
    DesignProperties properties;
    properties.pixelsPerInchX = 0.0;
    EXPECT_FALSE(document.setProperties(properties, "x"));
    EXPECT_FALSE(document.canUndo());
}

TEST(Document, PropertiesAndPaletteAreUndoable)
{
    Document document(DocumentState::create({20, 20}, kWhite));
    const Palette before = document.state().palette;
    ASSERT_TRUE(document.setPalette({"Two", {{kRed, "Red"}, {kWhite, "White"}}}, "Palette"));
    DesignProperties properties = document.state().properties;
    properties.unit = LengthUnit::Inch;
    ASSERT_TRUE(document.setProperties(properties, "Units"));
    document.undo();
    document.undo();
    EXPECT_EQ(document.state().palette, before);
    EXPECT_EQ(document.state().properties, DesignProperties{});
}

TEST(ProtectedColors, DrawingLeavesThemAlone)
{
    using namespace loom;
    constexpr Rgba8 red{200, 0, 0, 255};
    constexpr Rgba8 blue{0, 0, 200, 255};
    DocumentState state = DocumentState::create({20, 4}, kWhite);
    state.layers[0].pixels.fillSpan(1, 5, 8, red);
    state.layers[0].pixels.fillSpan(1, 10, 12, blue);
    Document document(state);
    document.setProtectedColors({red});
    const auto row = [&] {
        std::string text;
        for (int x = 0; x < 20; ++x) {
            const Rgba8 c = document.state().layers[0].pixels.pixel(x, 1);
            text += c == red ? 'r' : c == blue ? 'b' : c == kBlack ? 'k' : '.';
        }
        return text;
    };
    auto edit = document.beginPixelEdit(document.state().activeLayer, "Draw");
    edit->fillSpan(1, 2, 14, kBlack);
    EXPECT_EQ(row(), "..kkkrrrkkkkkk......");
    // Red that this stroke has drawn itself may be drawn over.
    edit->fillSpan(1, 0, 3, red);
    edit->fillSpan(1, 1, 9, blue);
    EXPECT_EQ(row(), "rbbbbrrrbkkkkk......");
    EXPECT_TRUE(edit->commit());
    document.undo();
    EXPECT_EQ(row(), ".....rrr..bb........");

    // Together with a selection both hold.
    auto mask = std::make_shared<MaskGrid>(Size{20, 4});
    mask->fillSpan(1, 4, 7, 255);
    DocumentState next = document.snapshot();
    next.selection = mask;
    ASSERT_TRUE(document.apply(next, "Select"));
    edit = document.beginPixelEdit(document.state().activeLayer, "Draw");
    edit->fillSpan(1, 0, 20, kBlack);
    EXPECT_EQ(row(), "....krrr..bb........");
    edit->cancel();
    document.setProtectedColors({});
    edit = document.beginPixelEdit(document.state().activeLayer, "Draw");
    edit->fillSpan(1, 0, 20, kBlack);
    EXPECT_EQ(row(), "....kkkr..bb........");
}
