#include "ui/features/WifImportDialog.h"

#include "ui/ColorPanel.h"
#include "ui/EngineText.h"

#include <QDialogButtonBox>
#include <QImage>
#include <QLabel>
#include <QPixmap>
#include <QRadioButton>
#include <QStringDecoder>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

/// The upper left part of the cloth, each crossing in the colour of the thread on top.
QPixmap clothPicture(const WifDraft& draft)
{
    constexpr int kSide = 360;
    const int ends = std::min(draft.plan.ends(), 120);
    const int picks = std::min(draft.plan.picks(), 60);
    QImage image(ends, picks, QImage::Format_RGB32);
    for (int pick = 0; pick < picks; ++pick) {
        for (int end = 0; end < ends; ++end)
            image.setPixelColor(end, pick, toQColor(draft.plan.isWarpUp(end, pick) ? draft.warp[static_cast<std::size_t>(end)] : draft.weft[static_cast<std::size_t>(pick)]));
    }
    const int scale = std::max(1, std::min(kSide / ends, kSide / 2 / picks));
    return QPixmap::fromImage(image.scaled(ends * scale, picks * scale));
}

} // namespace

QString foreignText(const std::string& text)
{
    QStringDecoder utf8(QStringDecoder::Utf8);
    const QString decoded = utf8.decode(QByteArray::fromStdString(text));
    return utf8.hasError() ? QString::fromLatin1(QByteArray::fromStdString(text)) : decoded;
}

WifImportDialog::WifImportDialog(const WifDraft& draft, std::optional<Weave> repeat, QWidget* parent)
    : QDialog(parent), m_repeat(std::move(repeat)), m_asWeave(new QRadioButton(tr("As a weave, in the weave editor")))
{
    setObjectName(u"wifImport"_s);
    setWindowTitle(tr("Import WIF"));
    QString about = tr("%1 ends, %2 picks, %3 shafts.").arg(draft.plan.ends()).arg(draft.plan.picks()).arg(draft.shafts);
    if (!draft.title.empty())
        about.prepend(u"“%1” – "_s.arg(foreignText(draft.title)));
    if (m_repeat)
        about += u' ' + tr("The smallest repeat has %1 ends and %2 picks.").arg(m_repeat->ends()).arg(m_repeat->picks());
    auto* text = new QLabel(about);
    text->setObjectName(u"wifAbout"_s);
    text->setTextFormat(Qt::PlainText);
    text->setWordWrap(true);
    auto* picture = new QLabel;
    picture->setPixmap(clothPicture(draft));
    auto* asDesign = new QRadioButton(tr("As a new design with one pixel for every crossing"));
    m_asWeave->setObjectName(u"wifAsWeave"_s);
    asDesign->setObjectName(u"wifAsDesign"_s);
    asDesign->setToolTip(tr("Takes the colours and densities of the threads along"));
    m_asWeave->setEnabled(m_repeat.has_value());
    if (!m_repeat)
        m_asWeave->setToolTip(tr("The repeat is larger than %1 threads.").arg(TextileData::kMaxWeaveThreads));
    (m_repeat ? m_asWeave : asDesign)->setChecked(true);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(text);
    layout->addWidget(picture);
    layout->addWidget(m_asWeave);
    layout->addWidget(asDesign);
    if (!draft.notes.empty()) {
        QStringList notes;
        for (const WifDraft::Note& note : draft.notes) {
            const QString line = engineText(note.text);
            notes << (line.contains(u"%1"_s) ? line.arg(note.count) : line);
        }
        auto* label = new QLabel(notes.join(u'\n'));
        label->setObjectName(u"wifNotes"_s);
        label->setWordWrap(true);
        layout->addWidget(label);
    }
    layout->addWidget(buttons);
}

std::optional<Weave> WifImportDialog::weave() const { return m_asWeave->isChecked() ? m_repeat : std::nullopt; }

} // namespace loom::ui
