#include "ui/ParamForm.h"

#include "ui/ColorPanel.h"
#include "ui/EngineText.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

namespace loom::ui {
namespace {

QIcon swatchIcon(Rgba8 color)
{
    QPixmap pixmap(28, 16);
    pixmap.fill(Qt::white);
    QPainter painter(&pixmap);
    painter.fillRect(pixmap.rect(), QBrush(QColor(0xC0, 0xC0, 0xC0), Qt::Dense4Pattern));
    painter.fillRect(pixmap.rect(), toQColor(color));
    painter.setPen(QColor(0, 0, 0, 120));
    painter.drawRect(pixmap.rect().adjusted(0, 0, -1, -1));
    return pixmap;
}

/// Asks for a colour, offering the design's palette as custom colours.
std::optional<Rgba8> askColor(QWidget* parent, Rgba8 current, const std::vector<Rgba8>& palette)
{
    QColorDialog dialog(toQColor(current), parent);
    dialog.setOption(QColorDialog::ShowAlphaChannel);
    for (int i = 0; i < QColorDialog::customCount() && i < static_cast<int>(palette.size()); ++i)
        QColorDialog::setCustomColor(i, toQColor(palette[static_cast<std::size_t>(i)]));
    if (dialog.exec() != QDialog::Accepted)
        return std::nullopt;
    return fromQColor(dialog.currentColor());
}

} // namespace

ParamForm::ParamForm(QWidget* parent) : QWidget(parent)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
}

void ParamForm::store(const std::string& id, ParamValue value)
{
    if (m_loading)
        return;
    m_values.set(id, std::move(value));
    Q_EMIT changed();
}

void ParamForm::setValues(const ParamSet& values)
{
    m_loading = true;
    m_values = values;
    for (const auto& [id, load] : m_loaders)
        load(values);
    m_loading = false;
}

void ParamForm::setParameters(const std::vector<ParamSpec>& specs, const ParamSet& values,
                              const std::vector<Rgba8>& palette)
{
    delete m_content;
    m_loaders.clear();
    m_content = new QWidget;
    layout()->addWidget(m_content);
    auto* form = new QFormLayout(m_content);
    form->setContentsMargins(0, 0, 0, 0);

    for (const ParamSpec& spec : specs) {
        const std::string id = spec.id;
        QWidget* field = nullptr;
        switch (spec.type) {
        case ParamType::Bool: {
            auto* box = new QCheckBox(engineText(spec.label));
            connect(box, &QCheckBox::toggled, this, [this, id](bool on) { store(id, on); });
            m_loaders[id] = [box, id](const ParamSet& v) { box->setChecked(v.boolean(id)); };
            field = box;
            break;
        }
        case ParamType::Integer: {
            auto* box = new QSpinBox;
            box->setRange(static_cast<int>(spec.minimum), static_cast<int>(spec.maximum));
            box->setSuffix(engineText(spec.suffix));
            connect(box, &QSpinBox::valueChanged, this, [this, id](int v) { store(id, std::int64_t{v}); });
            m_loaders[id] = [box, id](const ParamSet& v) { box->setValue(v.integer(id)); };
            field = box;
            break;
        }
        case ParamType::Real: {
            auto* box = new QDoubleSpinBox;
            box->setDecimals(spec.decimals);
            box->setRange(spec.minimum, spec.maximum);
            box->setSingleStep(spec.maximum - spec.minimum <= 2.0 ? 0.05 : 1.0);
            box->setSuffix(engineText(spec.suffix));
            connect(box, &QDoubleSpinBox::valueChanged, this, [this, id](double v) { store(id, v); });
            m_loaders[id] = [box, id](const ParamSet& v) { box->setValue(v.real(id)); };
            field = box;
            break;
        }
        case ParamType::Choice: {
            auto* box = new QComboBox;
            for (const ParamChoice& choice : spec.choices)
                box->addItem(engineText(choice.label), QString::fromStdString(choice.id));
            connect(box, &QComboBox::currentIndexChanged, this,
                    [this, id, box] { store(id, box->currentData().toString().toStdString()); });
            m_loaders[id] = [box, id](const ParamSet& v) {
                box->setCurrentIndex(std::max(0, box->findData(QString::fromStdString(v.text(id)))));
            };
            field = box;
            break;
        }
        case ParamType::Color: {
            auto* button = new QPushButton;
            const auto show = [button](Rgba8 color) {
                button->setIcon(swatchIcon(color));
                button->setIconSize({28, 16});
                button->setText(QString::fromStdString(toHex(color)));
            };
            connect(button, &QPushButton::clicked, this, [this, id, show, palette] {
                if (const auto color = askColor(window(), m_values.color(id), palette)) {
                    show(*color);
                    store(id, toHex(*color));
                }
            });
            m_loaders[id] = [show, id](const ParamSet& v) { show(v.color(id)); };
            field = button;
            break;
        }
        case ParamType::ColorList: {
            auto* box = new QWidget;
            auto* column = new QVBoxLayout(box);
            column->setContentsMargins(0, 0, 0, 0);
            auto* swatches = new SwatchGrid;
            auto* row = new QHBoxLayout;
            auto* add = new QToolButton;
            add->setText(tr("Add…"));
            auto* remove = new QToolButton;
            remove->setText(tr("Remove"));
            auto* usePalette = new QToolButton;
            usePalette->setText(tr("Use Palette"));
            usePalette->setEnabled(!palette.empty());
            row->addWidget(add);
            row->addWidget(remove);
            row->addWidget(usePalette);
            row->addStretch();
            column->addWidget(swatches);
            column->addLayout(row);
            const auto show = [swatches, remove](const std::vector<Rgba8>& colors) {
                Palette shown;
                for (const Rgba8 color : colors)
                    shown.entries.push_back({color, toHex(color)});
                swatches->setPalette(shown);
                remove->setEnabled(!colors.empty());
            };
            const auto change = [this, id, show](const std::vector<Rgba8>& colors) {
                show(colors);
                ParamSet holder;
                holder.setColors(id, colors);
                store(id, holder.values().at(id));
            };
            connect(add, &QToolButton::clicked, this, [this, id, change, palette] {
                if (const auto color = askColor(window(), kWhite, palette)) {
                    std::vector<Rgba8> colors = m_values.colors(id);
                    colors.push_back(*color);
                    change(colors);
                }
            });
            connect(remove, &QToolButton::clicked, this, [this, id, change, swatches] {
                std::vector<Rgba8> colors = m_values.colors(id);
                if (const auto index = swatches->current(); index && *index < colors.size()) {
                    colors.erase(colors.begin() + static_cast<std::ptrdiff_t>(*index));
                    change(colors);
                }
            });
            connect(usePalette, &QToolButton::clicked, this, [change, palette] { change(palette); });
            connect(swatches, &SwatchGrid::editRequested, this, [this, id, change, palette](std::size_t index) {
                std::vector<Rgba8> colors = m_values.colors(id);
                if (index >= colors.size())
                    return;
                if (const auto color = askColor(window(), colors[index], palette)) {
                    colors[index] = *color;
                    change(colors);
                }
            });
            m_loaders[id] = [show, id](const ParamSet& v) { show(v.colors(id)); };
            field = box;
            break;
        }
        case ParamType::Text: {
            auto* edit = new QLineEdit;
            connect(edit, &QLineEdit::textEdited, this,
                    [this, id](const QString& text) { store(id, text.toStdString()); });
            m_loaders[id] = [edit, id](const ParamSet& v) { edit->setText(QString::fromStdString(v.text(id))); };
            field = edit;
            break;
        }
        }
        field->setObjectName(QString::fromStdString(id));
        field->setToolTip(engineText(spec.help));
        if (spec.type == ParamType::Bool)
            form->addRow(field);
        else
            form->addRow(engineText(spec.label) + u':', field);
    }
    setValues(values);
}

} // namespace loom::ui
