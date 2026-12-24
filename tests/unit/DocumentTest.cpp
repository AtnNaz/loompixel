#include "document/Document.h"

#include <gtest/gtest.h>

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
