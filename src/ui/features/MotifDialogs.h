#pragma once

#include "motifs/MotifLibrary.h"

#include <QDialog>
#include <QStringList>

class QComboBox;
class QLineEdit;
class QPlainTextEdit;

namespace loom::ui {

class ParamForm;

/// Name, category, tags and notes of a motif.
class MotifDetailsDialog final : public QDialog {
    Q_OBJECT

public:
    MotifDetailsDialog(const QString& title, const MotifDetails& details, const QStringList& categories,
                       QWidget* parent = nullptr);
    [[nodiscard]] MotifDetails details() const;

private:
    QLineEdit* m_name;
    QComboBox* m_category;
    QLineEdit* m_tags;
    QPlainTextEdit* m_notes;
};

/// Rotation, flipping and scaling of motifs in the library.
class MotifTransformDialog final : public QDialog {
    Q_OBJECT

public:
    explicit MotifTransformDialog(int motifCount, QWidget* parent = nullptr);
    [[nodiscard]] MotifTransform transform() const;
    [[nodiscard]] bool replacesOriginal() const;

private:
    ParamForm* m_form;
};

} // namespace loom::ui
