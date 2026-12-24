#pragma once

#include "application/DocumentSession.h"

#include <QObject>
#include <QPointer>
#include <QThreadPool>
#include <QTimer>
#include <QWidget>

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>

class QLabel;

namespace loom::ui {

/// Shows one colourway on the canvas, with a bar above the canvas that says so.
///
/// It is a mode of one document and lasts while the user looks around, chooses
/// colours and layers, or edits the colourway, whose new colours then appear. It
/// ends by itself when the pixels of the design change, because one cannot draw
/// in colours that the design does not have, and when a dialog or tool wants to
/// show a preview of its own. The design is never changed.
class ColorwayPreview final : public QObject {
    Q_OBJECT

public:
    explicit ColorwayPreview(QObject* parent = nullptr);
    ~ColorwayPreview() override;

    /// Replaces a colourway that is shown already.
    void show(DocumentSession& session, QWidget& canvas, std::uint64_t colorway);
    void end();
    /// The colourway shown for this document.
    [[nodiscard]] std::optional<std::uint64_t> shownFor(const DocumentSession* session) const;

Q_SIGNALS:
    /// The mode started, ended or changed to another colourway. `reason` tells
    /// why it ended if the user did not ask for it.
    void changed(const QString& reason);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void onDocumentChanged(const DocumentChange& change);
    void refresh();
    void finish(const QString& reason);
    void placeBar();

    QPointer<DocumentSession> m_session;
    QPointer<QWidget> m_canvas;
    QPointer<QWidget> m_bar;
    QPointer<QLabel> m_text;
    std::uint64_t m_colorway = 0;
    bool m_visible = false; ///< the document's preview is ours
    bool m_setting = false; ///< the change being reported is our own
    QTimer m_refresh;
    std::shared_ptr<std::atomic<bool>> m_cancelled; ///< of the running calculation
    QThreadPool m_pool;
};

} // namespace loom::ui
