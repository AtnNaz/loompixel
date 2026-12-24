#include "ui/features/YarnColorsDialog.h"

#include "ui/ColorPanel.h"
#include "ui/EngineText.h"
#include "ui/GeneratedNames.h"
#include "ui/features/TextileWorkspace.h"
#include "ui/features/ThreadSystemsEdit.h"

#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QPixmap>
#include <QPointer>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <map>
#include <string>
#include <utility>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

constexpr std::size_t kMaxColors = 64;
enum Column { DesignColumn, ShareColumn, WeftColumn, WeftYarnColumn, WarpColumn, WarpYarnColumn };

QIcon swatch(Rgba8 color)
{
    QPixmap pixmap(16, 16);
    pixmap.fill(toQColor(color));
    return pixmap;
}

/// The weave that a colour of the design gets.
std::string weaveOf(const TextileData& data, Rgba8 color)
{
    const WeaveAssignment* assignment = data.findAssignment(color);
    return assignment ? assignment->weave : data.groundWeave;
}

} // namespace

YarnColorsDialog::YarnColorsDialog(TextileWorkspace& workspace, DocumentState design, QWidget* parent)
    : QDialog(parent), m_workspace(workspace), m_design(std::move(design)), m_rules(workspace.data().yarnRules),
      m_table(new QTreeWidget), m_note(new QLabel), m_count(this), m_task(this)
{
    setObjectName(u"yarnColors"_s);
    setWindowTitle(tr("Thread Colours from the Design"));
    m_table->setObjectName(u"yarnRules"_s);
    m_table->setHeaderLabels({tr("Colour of the design"), tr("Share"), tr("Weft"), tr("Yarn"), tr("Warp"), tr("Yarn")});
    m_table->setRootIsDecorated(false);
    m_table->setSelectionMode(QAbstractItemView::NoSelection);
    for (int i = 0; i < m_table->columnCount(); ++i)
        m_table->header()->setSectionResizeMode(i, QHeaderView::ResizeToContents);
    m_note->setObjectName(u"yarnNote"_s);
    m_note->setWordWrap(true);
    auto* explanation = new QLabel(
        tr("Say for each colour of the design which threads show it and in which yarn. Every pick then gets the yarn that its row "
           "needs, and every end the yarn of its column. Where a row needs nothing, the pick before goes on."));
    explanation->setWordWrap(true);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    m_ok = buttons->button(QDialogButtonBox::Ok);
    m_ok->setEnabled(false);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(explanation);
    layout->addWidget(m_table, 1);
    layout->addWidget(m_note);
    layout->addWidget(buttons);
    resize(760, 460);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    m_delay.setSingleShot(true);
    m_delay.setInterval(150);
    connect(&m_delay, &QTimer::timeout, this, &YarnColorsDialog::calculate);
    countColors();
}

void YarnColorsDialog::countColors()
{
    m_note->setText(tr("Counting the colours…"));
    struct Counted {
        ColorCounts counts;
        std::map<std::string, FaceSystem> faces; ///< by weave; only if there are no rules yet
    };
    m_count.start<Counted>(
        [design = m_design, data = m_workspace.data(), suggests = m_rules.empty()](const OperationContext& context) -> Result<Counted> {
            Result<ColorCounts> counts = loom::countColors(design, CountedPixels::Design, context);
            if (!counts)
                return counts.error();
            Counted result{std::move(counts).value(), {}};
            for (std::size_t i = 0; suggests && i < std::min(result.counts.colors.size(), kMaxColors + 1); ++i) {
                if (context.isCancelled())
                    return cancelledError();
                const std::string weave = weaveOf(data, result.counts.colors[i].color);
                if (const auto [face, isNew] = result.faces.try_emplace(weave); isNew)
                    face->second = systemOnFace(data, weave).value_or(FaceSystem{});
            }
            return result;
        },
        [this](Result<Counted> counted) {
            if (!counted) {
                m_note->setText(engineText(counted.error().message));
                return;
            }
            const ColorCounts& counts = counted.value().counts;
            const double total = static_cast<double>(std::max<std::uint64_t>(1, counts.total()));
            std::size_t skipped = 0;
            for (const ColorCount& entry : counts.colors) {
                if (entry.color.a == 0)
                    continue;
                if (m_colors.size() >= kMaxColors) {
                    ++skipped;
                    continue;
                }
                m_colors.push_back(entry.color);
                m_shares.push_back(100.0 * static_cast<double>(entry.pixels) / total);
            }
            if (skipped > 0)
                m_skipped = tr("The design has %1 colours; only the most frequent ones are listed. Reduce the colours first "
                               "(Colours menu).")
                                .arg(counts.colors.size());
            if (m_rules.empty()) {
                // To begin with, the system that one sees most in the weave of a colour shows it
                // in a yarn of the same colour.
                const std::map<std::string, FaceSystem>& faces = counted.value().faces;
                for (Rgba8 color : m_colors) {
                    const auto known = faces.find(weaveOf(m_workspace.data(), color));
                    const FaceSystem face = known == faces.end() ? FaceSystem{} : known->second;
                    const Rgba8 design = color;
                    color.a = 255;
                    m_rules.push_back({design, face.warp, face.system, color});
                }
            }
            showRules();
            calculate();
        });
}

const YarnRule* YarnColorsDialog::ruleOf(Rgba8 design, bool warp) const
{
    const auto found = std::find_if(m_rules.begin(), m_rules.end(),
                                    [&](const YarnRule& rule) { return rule.design == design && rule.warp == warp; });
    return found == m_rules.end() ? nullptr : &*found;
}

void YarnColorsDialog::setRule(Rgba8 design, bool warp, int system, std::optional<Rgba8> yarn)
{
    const auto found = std::find_if(m_rules.begin(), m_rules.end(),
                                    [&](const YarnRule& rule) { return rule.design == design && rule.warp == warp; });
    if (system < 0) {
        if (found != m_rules.end())
            m_rules.erase(found);
    } else if (found != m_rules.end()) {
        found->system = system;
        if (yarn)
            found->yarn = *yarn;
    } else {
        Rgba8 color = yarn.value_or(design);
        color.a = 255;
        m_rules.push_back({design, warp, system, color});
    }
    m_ok->setEnabled(false);
    m_task.cancel();
    m_delay.start();
}

void YarnColorsDialog::showRules()
{
    m_table->clear();
    const TextileData& data = m_workspace.data();
    const QLocale locale;
    for (std::size_t row = 0; row < m_colors.size(); ++row) {
        const Rgba8 design = m_colors[row];
        auto* item = new QTreeWidgetItem(m_table);
        item->setIcon(DesignColumn, swatch(design));
        item->setText(DesignColumn, colorLabel(m_design.palette, design));
        item->setText(ShareColumn, locale.toString(m_shares[row], 'f', 1) + u" %"_s);
        for (const bool warp : {false, true}) {
            auto* systems = new QComboBox;
            systems->setObjectName((warp ? u"yarnWarp%1"_s : u"yarnWeft%1"_s).arg(row));
            systems->addItem(tr("not shown"));
            for (int i = 0; i < (warp ? data.warpSystems() : data.weftSystems()); ++i)
                systems->addItem(systemLabel(data, warp, i));
            auto* yarn = new QPushButton;
            yarn->setObjectName((warp ? u"yarnWarpColor%1"_s : u"yarnWeftColor%1"_s).arg(row));
            const auto show = [this, design, warp, systems, yarn] {
                const YarnRule* rule = ruleOf(design, warp);
                systems->setCurrentIndex(rule ? rule->system + 1 : 0);
                yarn->setEnabled(rule);
                yarn->setIcon(rule ? swatch(rule->yarn) : QIcon());
                yarn->setText(rule ? colorLabel(m_design.palette, rule->yarn) : QString());
            };
            show();
            connect(systems, &QComboBox::activated, this, [this, design, warp, show](int index) {
                setRule(design, warp, index - 1, std::nullopt);
                show();
            });
            connect(yarn, &QPushButton::clicked, this, [this, design, warp, show] {
                const YarnRule* rule = ruleOf(design, warp);
                if (!rule)
                    return;
                const int system = rule->system;
                const QPointer<YarnColorsDialog> guard(this);
                const QColor chosen = QColorDialog::getColor(toQColor(rule->yarn), this, tr("Colour of the Yarn"));
                if (!guard || !chosen.isValid())
                    return;
                setRule(design, warp, system, fromQColor(chosen));
                show();
            });
            m_table->setItemWidget(item, warp ? WarpColumn : WeftColumn, systems);
            m_table->setItemWidget(item, warp ? WarpYarnColumn : WeftYarnColumn, yarn);
        }
    }
}

void YarnColorsDialog::showNote(const QString& text) { m_note->setText(m_skipped.isEmpty() ? text : m_skipped + u'\n' + text); }

void YarnColorsDialog::calculate()
{
    m_ok->setEnabled(false);
    m_task.start<ThreadSelection>(
        [design = m_design, data = m_workspace.data(), rules = m_rules](const OperationContext& context) {
            return selectThreads(design, data, rules, context);
        },
        [this](Result<ThreadSelection> result) {
            if (!result) {
                showNote(engineText(result.error().message));
                return;
            }
            m_selection = std::move(result).value();
            m_ok->setEnabled(true);
            if (m_selection.systems.empty())
                showNote(tr("No threads change: none of these colours is shown by a warp or a weft."));
            else if (m_selection.missingCount == 0)
                showNote(tr("Every row and column gets all the yarns it needs."));
            else
                showNote(tr("%1 times a row or column needs more yarns than its system has threads there. The yarns with the "
                                   "most pixels win. The check shows the places; more picks per pixel or a further weft system help.")
                                    .arg(m_selection.missingCount));
        });
}

} // namespace loom::ui
