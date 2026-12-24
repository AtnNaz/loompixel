#include "ui/features/ReportDesigner.h"

#include "ui/EngineText.h"
#include "ui/FeatureHost.h"
#include "ui/ParamForm.h"
#include "ui/ScreenFit.h"
#include "ui/features/ReportPrintDialog.h"

#include <QAction>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;
using namespace loom::reports;

constexpr double kFitPage = 0.0; ///< in the zoom list, instead of a factor

// The labels go through engineText(), as those of operations do.

std::vector<ParamSpec> specsFor(BlockType type)
{
    std::vector<ParamSpec> specs{ParamSpec::boolean("showHeading", "Show heading", true),
                                 ParamSpec::text("heading", "Heading", "").withHelp("Leave empty for the usual heading.")};
    if (blockUses(type, BlockOption::Scale)) {
        specs.push_back(ParamSpec::choice("size", "Size", "fit", {{"fit", "Fit the page"}, {"true", "True to scale"}})
                            .withHelp("True to scale prints the physical size, on several sheets if necessary."));
        specs.push_back(ParamSpec::real("reduction", "Reduction (1 = full size)", 1.0, 0.1, 1000.0)
                            .withHelp("Only true to scale: 2 prints 1:2, half as wide and high."));
        specs.push_back(ParamSpec::real("overlap", "Overlap of sheets", 0.0, 0.0, 30.0, 1, " mm")
                            .withHelp("Only true to scale: how much neighbouring sheets have in common, for gluing."));
    }
    if (blockUses(type, BlockOption::Repeats)) {
        specs.push_back(ParamSpec::integer("repeatsX", "Repeats across", 3, 1, 20));
        specs.push_back(ParamSpec::integer("repeatsY", "Repeats down", 3, 1, 20));
    }
    if (blockUses(type, BlockOption::Height))
        specs.push_back(ParamSpec::real("height", "Greatest height", 0.0, 0.0, 5000.0, 0, " mm")
                            .withHelp("Only when fitting the page. 0 takes all the room there is."));
    if (blockUses(type, BlockOption::Columns))
        specs.push_back(ParamSpec::integer("columns", "Columns", 4, 1, 12));
    if (blockUses(type, BlockOption::Rows))
        specs.push_back(ParamSpec::integer("rows", "Most colours listed", 50, 1, 256));
    if (blockUses(type, BlockOption::Formulas))
        specs.push_back(ParamSpec::boolean("formulas", "Formulas and assumptions", true));
    return specs;
}

ParamSet valuesOf(const ReportBlock& block)
{
    ParamSet values;
    values.set("showHeading", block.showHeading);
    values.set("heading", block.heading.toStdString().c_str());
    values.set("size", block.trueToScale ? "true" : "fit");
    values.set("reduction", block.reduction);
    values.set("overlap", block.overlap);
    values.set("height", block.height);
    values.set("repeatsX", block.repeatsX);
    values.set("repeatsY", block.repeatsY);
    values.set("columns", block.columns);
    values.set("rows", block.rows);
    values.set("formulas", block.formulas);
    return values;
}

void store(const ParamSet& values, ReportBlock& block)
{
    block.showHeading = values.boolean("showHeading");
    block.heading = QString::fromStdString(values.text("heading"));
    block.trueToScale = values.text("size") == "true";
    block.reduction = values.real("reduction");
    block.overlap = values.real("overlap");
    block.height = values.real("height");
    block.repeatsX = values.integer("repeatsX");
    block.repeatsY = values.integer("repeatsY");
    block.columns = values.integer("columns");
    block.rows = values.integer("rows");
    block.formulas = values.boolean("formulas");
}

const char* const kLineNames[] = {"headerLeft", "headerMiddle", "headerRight", "footerLeft", "footerMiddle", "footerRight"};
const char* const kLineLabels[] = {"Header left", "Header middle", "Header right", "Footer left", "Footer middle", "Footer right"};

std::vector<ParamSpec> pageSpecs()
{
    std::vector<ParamChoice> papers;
    for (const QString& name : paperSizes())
        papers.push_back({name.toStdString(), name.toStdString()});
    std::vector<ParamSpec> specs{
        ParamSpec::choice("paper", "Paper", "A4", papers),
        ParamSpec::real("width", "Custom width", 210.0, kMinPaperSide, kMaxPaperSide, 1, " mm").withHelp("Only for custom paper."),
        ParamSpec::real("height", "Custom height", 297.0, kMinPaperSide, kMaxPaperSide, 1, " mm").withHelp("Only for custom paper."),
        ParamSpec::boolean("landscape", "Landscape", false),
        ParamSpec::real("left", "Left margin", 15.0, 0.0, kMaxMargin, 1, " mm"),
        ParamSpec::real("top", "Top margin", 15.0, 0.0, kMaxMargin, 1, " mm"),
        ParamSpec::real("right", "Right margin", 15.0, 0.0, kMaxMargin, 1, " mm"),
        ParamSpec::real("bottom", "Bottom margin", 15.0, 0.0, kMaxMargin, 1, " mm"),
    };
    for (std::size_t i = 0; i < std::size(kLineNames); ++i)
        specs.push_back(ParamSpec::text(kLineNames[i], kLineLabels[i], "")
                            .withHelp("May contain {title}, {author}, {date}, {file}, {page} and {pages}."));
    return specs;
}

ParamSet pageValues(const ReportTemplate& report)
{
    ParamSet values;
    values.set("paper", report.pageSize.toStdString().c_str());
    values.set("width", report.customSize.width());
    values.set("height", report.customSize.height());
    values.set("landscape", report.landscape);
    values.set("left", report.margins.left());
    values.set("top", report.margins.top());
    values.set("right", report.margins.right());
    values.set("bottom", report.margins.bottom());
    for (std::size_t i = 0; i < std::size(kLineNames); ++i)
        values.set(kLineNames[i], (i < 3 ? report.header[i] : report.footer[i - 3]).toStdString().c_str());
    return values;
}

void storePage(const ParamSet& values, ReportTemplate& report)
{
    report.pageSize = QString::fromStdString(values.text("paper"));
    report.customSize = {values.real("width"), values.real("height")};
    report.landscape = values.boolean("landscape");
    report.margins = {values.real("left"), values.real("top"), values.real("right"), values.real("bottom")};
    for (std::size_t i = 0; i < std::size(kLineNames); ++i)
        (i < 3 ? report.header[i] : report.footer[i - 3]) = QString::fromStdString(values.text(kLineNames[i]));
}

struct Rendered {
    ReportContentPtr content;
    std::shared_ptr<const ReportDocument> document;
    int page = 0;
    QImage image;
};

} // namespace

ReportDesigner::ReportDesigner(FeatureHost& host, ReportStore& store, ReportSource source, QWidget* parent)
    : QDialog(parent), m_host(host), m_store(store), m_source(std::move(source)), m_task(this)
{
    setWindowTitle(tr("Report Designer"));
    setWindowFlag(Qt::WindowMaximizeButtonHint);

    auto* splitter = new QSplitter;
    splitter->addWidget(createEditor());
    splitter->addWidget(createPreview());
    splitter->setStretchFactor(1, 1);
    splitter->setChildrenCollapsible(false);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    const auto addButton = [&](const QString& text, const QString& name, auto handler) {
        QPushButton* button = buttons->addButton(text, QDialogButtonBox::ActionRole);
        button->setObjectName(name);
        button->setAutoDefault(false);
        connect(button, &QPushButton::clicked, this, handler);
    };
    const auto exported = [this](const QString& path) { m_status->setText(tr("Exported %1").arg(QFileInfo(path).fileName())); };
    // The callbacks may outlive the dialog.
    const auto guarded = [guard = QPointer<ReportDesigner>(this), exported](const QString& path) {
        if (guard)
            exported(path);
    };
    addButton(tr("&Print…"), u"report.print"_s, [this] {
        saveNow();
        auto* dialog = new ReportPrintDialog(m_host, m_store, m_source, m_index, this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->open();
    });
    addButton(tr("Export P&DF…"), u"report.pdf"_s, [this, guarded] { askForReportPdf(m_host, this, m_source, report(), guarded); });
    addButton(tr("Export &Excel…"), u"report.excel"_s, [this, guarded] { askForReportWorkbook(m_host, this, m_source, guarded); });
    m_status = new QLabel;
    m_status->setObjectName(u"report.status"_s);

    auto* bottom = new QHBoxLayout;
    bottom->addWidget(m_status, 1);
    bottom->addWidget(buttons);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(splitter, 1);
    layout->addLayout(bottom);
    resize(1080, 760);
    splitter->setSizes({360, 700});

    m_delay.setSingleShot(true);
    m_delay.setInterval(150);
    connect(&m_delay, &QTimer::timeout, this, &ReportDesigner::refreshPreview);
    onScreenScaleChange(*this, [this] { m_delay.start(); });
    m_saveSoon.setSingleShot(true);
    m_saveSoon.setInterval(500);
    connect(&m_saveSoon, &QTimer::timeout, this, &ReportDesigner::saveNow);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    rebuildTemplateList(m_store.lastUsed());
}

const ReportTemplate& ReportDesigner::report() const { return m_store.templates()[m_index].report; }

void ReportDesigner::done(int result)
{
    saveNow();
    m_task.cancel();
    QDialog::done(result);
}

// ------------------------------------------------------------------ editor

QWidget* ReportDesigner::createEditor()
{
    m_templates = new QComboBox;
    m_templates->setObjectName(u"report.templates"_s);
    m_templates->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_templates->setMinimumContentsLength(14);
    auto* more = new QToolButton;
    more->setText(tr("Template"));
    more->setPopupMode(QToolButton::InstantPopup);
    m_templateMenu = new QMenu(more);
    more->setMenu(m_templateMenu);
    const auto addAction = [this](const QString& text, const QString& name, void (ReportDesigner::*handler)()) {
        QAction* action = m_templateMenu->addAction(text);
        action->setObjectName(name);
        connect(action, &QAction::triggered, this, handler);
        return action;
    };
    QAction* create = m_templateMenu->addAction(tr("&New"));
    create->setObjectName(u"report.new"_s);
    connect(create, &QAction::triggered, this, [this] {
        ReportTemplate empty;
        empty.name = tr("New template");
        ReportBlock title;
        title.type = BlockType::Title;
        empty.blocks << title;
        rebuildTemplateList(m_store.add(empty));
    });
    addAction(tr("&Duplicate"), u"report.duplicate"_s, &ReportDesigner::duplicateTemplate);
    m_rename = addAction(tr("&Rename…"), u"report.rename"_s, &ReportDesigner::renameTemplate);
    m_delete = addAction(tr("De&lete…"), u"report.delete"_s, &ReportDesigner::deleteTemplate);
    m_templateMenu->addSeparator();
    addAction(tr("&Import…"), u"report.import"_s, &ReportDesigner::importTemplate);
    addAction(tr("&Export…"), u"report.export"_s, &ReportDesigner::exportTemplate);

    auto* hintText = new QLabel(tr("This template is built in and stays as it is."));
    hintText->setWordWrap(true);
    auto* hintButton = new QPushButton(tr("Duplicate to Edit"));
    hintButton->setAutoDefault(false);
    connect(hintButton, &QPushButton::clicked, this, &ReportDesigner::duplicateTemplate);
    m_builtInHint = new QWidget;
    m_builtInHint->setObjectName(u"report.builtIn"_s);
    auto* hint = new QHBoxLayout(m_builtInHint);
    hint->setContentsMargins(0, 0, 0, 0);
    hint->addWidget(hintText, 1);
    hint->addWidget(hintButton);

    // Contents
    m_blocks = new QListWidget;
    m_blocks->setObjectName(u"report.blocks"_s);
    m_blocks->setMinimumHeight(140);
    auto* add = new QToolButton;
    add->setObjectName(u"report.addBlock"_s);
    add->setText(tr("Add"));
    add->setPopupMode(QToolButton::InstantPopup);
    auto* types = new QMenu(add);
    for (const BlockType type : allBlockTypes()) {
        QAction* action = types->addAction(blockTypeName(type));
        action->setData(static_cast<int>(type));
        connect(action, &QAction::triggered, this, [this, type] { addBlock(type); });
    }
    add->setMenu(types);
    m_removeBlock = new QToolButton;
    m_removeBlock->setObjectName(u"report.removeBlock"_s);
    m_removeBlock->setText(tr("Remove"));
    m_up = new QToolButton;
    m_up->setObjectName(u"report.up"_s);
    m_up->setArrowType(Qt::UpArrow);
    m_up->setToolTip(tr("Move up"));
    m_down = new QToolButton;
    m_down->setObjectName(u"report.down"_s);
    m_down->setArrowType(Qt::DownArrow);
    m_down->setToolTip(tr("Move down"));
    auto* blockButtons = new QHBoxLayout;
    blockButtons->addWidget(add);
    blockButtons->addWidget(m_removeBlock);
    blockButtons->addStretch();
    blockButtons->addWidget(m_up);
    blockButtons->addWidget(m_down);
    m_blockForm = new ParamForm;
    m_blockForm->setObjectName(u"report.blockForm"_s);
    m_textLabel = new QLabel;
    m_textLabel->setWordWrap(true);
    m_text = new QPlainTextEdit;
    m_text->setObjectName(u"report.text"_s);
    m_text->setMinimumHeight(80);
    m_blockOptions = new QWidget;
    auto* options = new QVBoxLayout(m_blockOptions);
    options->setContentsMargins(0, 0, 0, 0);
    options->addWidget(m_blockForm);
    options->addWidget(m_textLabel);
    options->addWidget(m_text, 1);
    options->addStretch();
    auto* contents = new QWidget;
    auto* contentsLayout = new QVBoxLayout(contents);
    contentsLayout->addWidget(m_blocks, 1);
    contentsLayout->addLayout(blockButtons);
    contentsLayout->addWidget(m_blockOptions, 1);

    // Page
    m_pageForm = new ParamForm;
    m_pageForm->setObjectName(u"report.pageForm"_s);
    auto* placeholders = new QLabel(tr("Headers and footers may contain {title}, {author}, {date}, {file}, {page} and {pages}."));
    placeholders->setWordWrap(true);
    auto* pageContent = new QWidget;
    auto* pageLayout = new QVBoxLayout(pageContent);
    pageLayout->addWidget(m_pageForm);
    pageLayout->addWidget(placeholders);
    pageLayout->addStretch();
    auto* pageScroll = new QScrollArea;
    pageScroll->setFrameShape(QFrame::NoFrame);
    pageScroll->setWidgetResizable(true);
    pageScroll->setWidget(pageContent);

    m_tabs = new QTabWidget;
    m_tabs->setObjectName(u"report.tabs"_s);
    m_tabs->addTab(contents, tr("Contents"));
    m_tabs->addTab(pageScroll, tr("Page"));

    auto* top = new QHBoxLayout;
    top->addWidget(m_templates, 1);
    top->addWidget(more);
    auto* editor = new QWidget;
    auto* layout = new QVBoxLayout(editor);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addLayout(top);
    layout->addWidget(m_builtInHint);
    layout->addWidget(m_tabs, 1);

    connect(m_templates, &QComboBox::activated, this, [this](int index) {
        saveNow();
        selectTemplate(index);
    });
    connect(m_blocks, &QListWidget::currentRowChanged, this, [this] {
        if (!m_loading)
            showBlockOptions();
    });
    connect(m_removeBlock, &QToolButton::clicked, this, [this] {
        const int row = m_blocks->currentRow();
        change([row](ReportTemplate& t) { t.blocks.removeAt(row); });
        showBlocks(std::min(row, static_cast<int>(report().blocks.size()) - 1));
    });
    connect(m_up, &QToolButton::clicked, this, [this] { moveBlock(-1); });
    connect(m_down, &QToolButton::clicked, this, [this] { moveBlock(1); });
    connect(m_blockForm, &ParamForm::changed, this, [this] {
        const int row = m_blocks->currentRow();
        if (m_loading || row < 0)
            return;
        change([&](ReportTemplate& t) { store(m_blockForm->values(), t.blocks[row]); });
    });
    connect(m_text, &QPlainTextEdit::textChanged, this, [this] {
        const int row = m_blocks->currentRow();
        if (m_loading || row < 0)
            return;
        change([&](ReportTemplate& t) { t.blocks[row].text = m_text->toPlainText().left(kMaxTemplateText); });
    });
    connect(m_pageForm, &ParamForm::changed, this, [this] {
        if (!m_loading)
            change([this](ReportTemplate& t) { storePage(m_pageForm->values(), t); });
    });
    return editor;
}

void ReportDesigner::rebuildTemplateList(int current)
{
    const QSignalBlocker block(m_templates);
    m_templates->clear();
    for (const StoredTemplate& stored : m_store.templates())
        m_templates->addItem(stored.builtIn() ? tr("%1 (built-in)").arg(stored.report.name) : stored.report.name);
    selectTemplate(std::clamp(current, 0, m_templates->count() - 1));
}

void ReportDesigner::selectTemplate(int index)
{
    m_index = index;
    m_templates->setCurrentIndex(index);
    m_store.setLastUsed(index);
    m_status->clear();
    m_page = 0;
    m_relayout = true;
    const bool own = !m_store.templates()[index].builtIn();
    m_builtInHint->setVisible(!own);
    m_tabs->setEnabled(own);
    m_rename->setEnabled(own);
    m_delete->setEnabled(own);
    showPageOptions();
    showBlocks(0);
    m_delay.start(0);
}

void ReportDesigner::change(const std::function<void(ReportTemplate&)>& edit)
{
    if (m_store.templates()[m_index].builtIn())
        return;
    ReportTemplate next = report();
    edit(next);
    m_store.update(m_index, std::move(next));
    m_unsaved = true;
    m_relayout = true;
    m_saveSoon.start();
    m_delay.start(150);
}

void ReportDesigner::saveNow()
{
    m_saveSoon.stop();
    if (m_unsaved)
        m_store.save(m_index);
    m_unsaved = false;
}

void ReportDesigner::duplicateTemplate()
{
    saveNow();
    ReportTemplate copy = report();
    copy.name = tr("%1 copy").arg(copy.name);
    rebuildTemplateList(m_store.add(copy));
}

void ReportDesigner::renameTemplate()
{
    bool accepted = false;
    const QString name = QInputDialog::getText(this, tr("Rename Template"), tr("Name:"), QLineEdit::Normal, report().name, &accepted)
                             .simplified()
                             .left(100);
    if (!accepted || name.isEmpty() || name == report().name)
        return;
    QList<StoredTemplate> others = m_store.templates();
    others.removeAt(m_index);
    change([&](ReportTemplate& t) { t.name = freeTemplateName(others, name); });
    saveNow();
    rebuildTemplateList(m_index);
}

void ReportDesigner::deleteTemplate()
{
    if (QMessageBox::question(this, tr("Delete Template"), tr("Delete the template “%1”? This cannot be undone.").arg(report().name))
        != QMessageBox::Yes)
        return;
    m_saveSoon.stop();
    m_unsaved = false;
    m_store.remove(m_index);
    rebuildTemplateList(m_index - 1);
}

void ReportDesigner::importTemplate()
{
    const QString path = QFileDialog::getOpenFileName(this, tr("Import Report Template"), m_host.lastDirectory(),
                                                      tr("Report template (*.json)"));
    if (path.isEmpty())
        return;
    m_host.rememberDirectory(path);
    saveNow();
    m_store.importFile(path, this, [this](int index) { rebuildTemplateList(index); });
}

void ReportDesigner::exportTemplate()
{
    QString path = QFileDialog::getSaveFileName(this, tr("Export Report Template"),
                                                m_host.lastDirectory() + u'/' + tr("report-template") + u".json"_s,
                                                tr("Report template (*.json)"));
    if (path.isEmpty())
        return;
    if (QFileInfo(path).suffix().isEmpty())
        path += u".json"_s;
    m_host.rememberDirectory(path);
    m_store.exportFile(m_index, path);
}

// ------------------------------------------------------------------ blocks

void ReportDesigner::showBlocks(int current)
{
    m_loading = true;
    m_blocks->clear();
    for (const ReportBlock& block : report().blocks)
        m_blocks->addItem(blockTypeName(block.type));
    m_blocks->setCurrentRow(std::min(current, m_blocks->count() - 1));
    m_loading = false;
    showBlockOptions();
}

void ReportDesigner::showBlockOptions()
{
    const int row = m_blocks->currentRow();
    const bool has = row >= 0 && report().blocks[row].type != BlockType::PageBreak;
    m_loading = true;
    m_blockOptions->setVisible(has);
    if (has) {
        const ReportBlock& block = report().blocks[row];
        m_blockForm->setParameters(specsFor(block.type), valuesOf(block));
        const bool text = blockUses(block.type, BlockOption::Text);
        m_textLabel->setVisible(text);
        m_text->setVisible(text);
        m_textLabel->setText(block.type == BlockType::Title ? tr("Below the title (empty: the author):")
                                                            : tr("Text, which may contain {title}, {author}, {date} and {file}:"));
        m_text->setPlainText(block.text);
    }
    m_loading = false;
    updateButtons();
}

void ReportDesigner::showPageOptions()
{
    m_loading = true;
    m_pageForm->setParameters(pageSpecs(), pageValues(report()));
    m_loading = false;
}

void ReportDesigner::addBlock(BlockType type)
{
    if (report().blocks.size() >= kMaxBlocks)
        return;
    const int row = m_blocks->currentRow() + 1;
    change([&](ReportTemplate& t) {
        ReportBlock block;
        block.type = type;
        t.blocks.insert(row, block);
    });
    showBlocks(row);
}

void ReportDesigner::moveBlock(int by)
{
    const int row = m_blocks->currentRow();
    if (row < 0 || row + by < 0 || row + by >= m_blocks->count())
        return;
    change([&](ReportTemplate& t) { t.blocks.move(row, row + by); });
    showBlocks(row + by);
}

void ReportDesigner::updateButtons()
{
    const int row = m_blocks->currentRow();
    m_removeBlock->setEnabled(row >= 0);
    m_up->setEnabled(row > 0);
    m_down->setEnabled(row >= 0 && row < m_blocks->count() - 1);
}

// ----------------------------------------------------------------- preview

QWidget* ReportDesigner::createPreview()
{
    m_picture = new QLabel;
    m_picture->setObjectName(u"report.page"_s);
    m_picture->setAlignment(Qt::AlignCenter);
    m_area = new QScrollArea;
    m_area->setWidget(m_picture);
    m_area->setAlignment(Qt::AlignCenter);
    m_area->setBackgroundRole(QPalette::Dark);
    m_area->setMinimumSize(300, 300);
    m_area->viewport()->installEventFilter(this);
    m_back = new QToolButton;
    m_back->setObjectName(u"report.back"_s);
    m_back->setArrowType(Qt::LeftArrow);
    m_back->setToolTip(tr("Previous page"));
    m_forward = new QToolButton;
    m_forward->setObjectName(u"report.forward"_s);
    m_forward->setArrowType(Qt::RightArrow);
    m_forward->setToolTip(tr("Next page"));
    m_pageLabel = new QLabel;
    m_pageLabel->setObjectName(u"report.pageLabel"_s);
    m_zoom = new QComboBox;
    m_zoom->setObjectName(u"report.zoom"_s);
    m_zoom->addItem(tr("Whole page"), kFitPage);
    for (const double zoom : {0.5, 0.75, 1.0, 1.5, 2.0})
        m_zoom->addItem(tr("%1 %").arg(qRound(zoom * 100.0)), zoom);

    auto* top = new QHBoxLayout;
    top->addWidget(m_back);
    top->addWidget(m_pageLabel);
    top->addWidget(m_forward);
    top->addStretch();
    top->addWidget(m_zoom);
    auto* preview = new QWidget;
    auto* layout = new QVBoxLayout(preview);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addLayout(top);
    layout->addWidget(m_area, 1);
    connect(m_back, &QToolButton::clicked, this, [this] { showPage(m_page - 1); });
    connect(m_forward, &QToolButton::clicked, this, [this] { showPage(m_page + 1); });
    connect(m_zoom, &QComboBox::activated, this, &ReportDesigner::refreshPreview);
    return preview;
}

bool ReportDesigner::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_area->viewport() && event->type() == QEvent::Resize && m_zoom->currentData().toDouble() == kFitPage
        && m_index >= 0)
        m_delay.start(150);
    return QDialog::eventFilter(watched, event);
}

void ReportDesigner::showPage(int page)
{
    m_page = page;
    refreshPreview();
}

void ReportDesigner::refreshPreview()
{
    m_delay.stop();
    if (!m_document)
        m_pageLabel->setText(tr("Preparing…"));
    // The pages stay when only another one is shown, or at another size.
    const std::shared_ptr<const ReportDocument> known = m_relayout ? nullptr : m_document;
    const QSizeF paper = normalized(report()).paperSize();
    const double ratio = devicePixelRatioF();
    const double zoom = m_zoom->currentData().toDouble();
    double dpi = zoom * logicalDpiX() * ratio;
    if (zoom == kFitPage) {
        const QSizeF room = (QSizeF(m_area->viewport()->size()) - QSizeF(16.0, 16.0)).expandedTo(QSizeF(50.0, 50.0)) * ratio;
        dpi = 25.4 * std::min(room.width() / paper.width(), room.height() / paper.height());
    }
    dpi = std::min(dpi, 25.4 * 6000.0 / std::max(paper.width(), paper.height()));
    m_task.start<Rendered>(
        [known, source = m_source, report = report(), page = m_page, dpi](const OperationContext& context) -> Result<Rendered> {
            Rendered result;
            result.document = known;
            result.content = source.content;
            if (!known) {
                const Result<ReportContentPtr> content = source.collect();
                if (!content)
                    return content.error();
                result.content = content.value();
                Result<ReportDocument> document = layoutReport(report, content.value(), context);
                if (!document)
                    return document.error();
                result.document = std::make_shared<const ReportDocument>(std::move(document).value());
            }
            result.page = std::clamp(page, 0, static_cast<int>(result.document->pages.size()) - 1);
            result.image = pageImage(*result.document, result.page, dpi, context);
            if (result.image.isNull())
                return Error{ErrorCode::OutOfMemory, "There is not enough memory for the preview."};
            return result;
        },
        [this, ratio](Result<Rendered> result) {
            m_relayout = false;
            if (!result) {
                m_document.reset();
                m_relayout = true;
                m_picture->setText(engineText(result.error().message));
                m_picture->adjustSize();
                m_pageLabel->clear();
                m_back->setEnabled(false);
                m_forward->setEnabled(false);
                return;
            }
            Rendered& rendered = result.value();
            m_source.content = rendered.content;
            m_document = rendered.document;
            m_page = rendered.page;
            rendered.image.setDevicePixelRatio(ratio);
            m_picture->setPixmap(QPixmap::fromImage(rendered.image));
            m_picture->adjustSize();
            const int count = static_cast<int>(m_document->pages.size());
            m_pageLabel->setText(tr("Page %1 of %2").arg(m_page + 1).arg(count));
            m_back->setEnabled(m_page > 0);
            m_forward->setEnabled(m_page < count - 1);
        });
}

} // namespace loom::ui
