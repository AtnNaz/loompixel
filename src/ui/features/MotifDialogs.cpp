#include "ui/features/MotifDialogs.h"

#include "ui/EngineText.h"
#include "ui/ParamForm.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include <vector>

namespace loom::ui {

MotifDetailsDialog::MotifDetailsDialog(const QString& title, const MotifDetails& details,
                                       const QStringList& categories, QWidget* parent)
    : QDialog(parent)
    , m_name(new QLineEdit(details.name))
    , m_category(new QComboBox)
    , m_tags(new QLineEdit(details.tags.join(QStringLiteral(", "))))
    , m_notes(new QPlainTextEdit(details.notes))
{
    setWindowTitle(title);
    m_name->setObjectName(QStringLiteral("name"));
    m_name->selectAll();
    m_category->setObjectName(QStringLiteral("category"));
    m_category->setEditable(true);
    m_category->addItems(categories);
    m_category->setCurrentText(details.category);
    m_tags->setObjectName(QStringLiteral("tags"));
    m_tags->setPlaceholderText(tr("Separated by commas"));
    m_notes->setObjectName(QStringLiteral("notes"));
    m_notes->setTabChangesFocus(true);
    m_notes->setMaximumHeight(90);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    auto* form = new QFormLayout(this);
    form->addRow(tr("Name:"), m_name);
    form->addRow(tr("Category:"), m_category);
    form->addRow(tr("Tags:"), m_tags);
    form->addRow(tr("Notes:"), m_notes);
    form->addRow(buttons);
    setMinimumWidth(360);

    QPushButton* ok = buttons->button(QDialogButtonBox::Ok);
    const auto update = [this, ok] { ok->setEnabled(!cleanMotifDetails(this->details()).name.isEmpty()); };
    connect(m_name, &QLineEdit::textChanged, this, update);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    update();
}

MotifDetails MotifDetailsDialog::details() const
{
    return {m_name->text(), m_category->currentText(), m_tags->text().split(u',', Qt::SkipEmptyParts),
            m_notes->toPlainText()};
}

MotifTransformDialog::MotifTransformDialog(int motifCount, QWidget* parent) : QDialog(parent), m_form(new ParamForm)
{
    setWindowTitle(tr("Transform Motif"));
    const std::vector<ParamSpec> specs{
        ParamSpec::choice("rotation", "Rotation", "0",
                          {{"0", "None"}, {"90", "90° clockwise"}, {"180", "180°"}, {"270", "90° anticlockwise"}}),
        ParamSpec::boolean("flipX", "Flip horizontally", false),
        ParamSpec::boolean("flipY", "Flip vertically", false),
        ParamSpec::real("scale", "Scale", 100.0, 1.0, 1000.0, 1, " %"),
        ParamSpec::choice("result", "Result", "new", {{"new", "New motif"}, {"replace", "Replace the original"}}),
    };
    m_form->setParameters(specs, defaultParameters(specs));

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    auto* layout = new QVBoxLayout(this);
    if (motifCount > 1)
        layout->addWidget(new QLabel(tr("%1 motifs will be transformed.").arg(motifCount)));
    layout->addWidget(m_form);
    auto* hint = new QLabel(tr("Scaling repeats or leaves out whole pixels, so no new colours appear."));
    hint->setWordWrap(true);
    layout->addWidget(hint);
    layout->addWidget(buttons);
    setMinimumWidth(340);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

MotifTransform MotifTransformDialog::transform() const
{
    const ParamSet& values = m_form->values();
    return {values.real("scale") / 100.0, QString::fromStdString(values.text("rotation")).toDouble(),
            values.boolean("flipX"), values.boolean("flipY")};
}

bool MotifTransformDialog::replacesOriginal() const { return m_form->values().text("result") == "replace"; }

} // namespace loom::ui
