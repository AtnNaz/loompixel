#include "ui/features/ColorwayPreview.h"

#include "colorways/Colorway.h"
#include "ui/EngineText.h"

#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QtConcurrentRun>

#include <algorithm>
#include <exception>
#include <new>
#include <utility>

namespace loom::ui {

ColorwayPreview::ColorwayPreview(QObject* parent) : QObject(parent)
{
    m_pool.setMaxThreadCount(1);
    m_refresh.setSingleShot(true);
    m_refresh.setInterval(0); // documents must not be changed from inside their notifications
    connect(&m_refresh, &QTimer::timeout, this, &ColorwayPreview::refresh);
}

ColorwayPreview::~ColorwayPreview()
{
    if (m_cancelled)
        *m_cancelled = true;
    m_pool.waitForDone();
}

std::optional<std::uint64_t> ColorwayPreview::shownFor(const DocumentSession* session) const
{
    return m_session && m_session == session ? std::optional(m_colorway) : std::nullopt;
}

void ColorwayPreview::show(DocumentSession& session, QWidget& canvas, std::uint64_t colorway)
{
    if (m_session == &session && m_colorway == colorway)
        return;
    if (m_session != &session) {
        end();
        m_session = &session;
        m_canvas = &canvas;
        connect(&session, &DocumentSession::changed, this, &ColorwayPreview::onDocumentChanged);
        connect(&session, &QObject::destroyed, this, [this] { finish({}); });

        auto* bar = new QFrame(&canvas);
        bar->setObjectName(QStringLiteral("colorwayPreviewBar"));
        bar->setAutoFillBackground(true);
        bar->setFrameShape(QFrame::StyledPanel);
        bar->setCursor(Qt::ArrowCursor);
        QPalette colors = bar->palette();
        colors.setColor(QPalette::Window, colors.color(QPalette::Highlight));
        colors.setColor(QPalette::WindowText, colors.color(QPalette::HighlightedText));
        bar->setPalette(colors);
        auto* text = new QLabel;
        auto* button = new QPushButton(tr("End Preview"));
        button->setFocusPolicy(Qt::NoFocus);
        auto* layout = new QHBoxLayout(bar);
        layout->setContentsMargins(10, 4, 6, 4);
        layout->addWidget(text);
        layout->addWidget(button);
        connect(button, &QPushButton::clicked, this, &ColorwayPreview::end);
        canvas.installEventFilter(this);
        m_bar = bar;
        m_text = text;
    }
    m_colorway = colorway;
    refresh();
    if (m_session)
        Q_EMIT changed({});
}

void ColorwayPreview::end()
{
    if (!m_session)
        return;
    if (m_visible) {
        m_setting = true;
        m_session->document().clearPreview();
        m_setting = false;
    }
    finish({});
}

void ColorwayPreview::finish(const QString& reason)
{
    if (m_cancelled)
        *std::exchange(m_cancelled, nullptr) = true;
    m_refresh.stop();
    if (m_session)
        disconnect(m_session, nullptr, this, nullptr);
    if (m_canvas)
        m_canvas->removeEventFilter(this);
    if (m_bar) {
        m_bar->hide();
        m_bar->deleteLater(); // may be called from its own button
    }
    m_bar = nullptr;
    m_session = nullptr;
    m_canvas = nullptr;
    m_visible = false;
    m_colorway = 0;
    Q_EMIT changed(reason);
}

void ColorwayPreview::onDocumentChanged(const DocumentChange& change)
{
    if (m_setting)
        return;
    if (change.display) {
        // Every change of the document clears the preview first and is reported
        // afterwards, so an end alone does not say what happened.
        m_visible = false;
        if (m_session->document().hasPreview())
            finish(tr("The colourway preview ended because another preview is shown."));
        else
            m_refresh.start();
        return;
    }
    if (change.canvasSize || (!change.pixels.isEmpty() && !change.layers)) {
        finish(tr("The colourway preview ended because the design was edited."));
        return;
    }
    if (change.colorways || change.layers || change.selection || change.rapport || !m_visible)
        m_refresh.start();
}

void ColorwayPreview::refresh()
{
    if (!m_session)
        return;
    if (!m_bar) { // the document is being closed
        finish({});
        return;
    }
    const DocumentState& state = m_session->document().state();
    const Colorway* colorway = findColorway(state, m_colorway);
    if (!colorway) {
        end();
        return;
    }
    if (m_session->document().isEditing()) {
        finish(tr("The colourway preview ended because the design was edited."));
        return;
    }
    m_text->setText(tr("Preview of “%1”. The design has not changed.")
                        .arg(m_text->fontMetrics().elidedText(QString::fromStdString(colorway->name), Qt::ElideRight, 220)));
    placeBar();

    if (m_cancelled)
        *m_cancelled = true;
    const auto cancelled = m_cancelled = std::make_shared<std::atomic<bool>>(false);
    auto work = [cancelled, snapshot = state, map = ColorMap(colorway->mappings)]() mutable -> Result<DocumentState> {
        OperationContext context;
        context.cancelled = [cancelled] { return cancelled->load(); };
        const RecolorOptions options{true, snapshot.selection != nullptr};
        try {
            return recolored(std::move(snapshot), map, options, context);
        } catch (const std::bad_alloc&) {
            return Error{ErrorCode::OutOfMemory, "There is not enough memory for the preview."};
        } catch (const std::exception& e) {
            return Error{ErrorCode::Internal, e.what()};
        }
    };
    QtConcurrent::run(&m_pool, std::move(work)).then(this, [this, cancelled](QFuture<Result<DocumentState>> future) {
        if (*cancelled || !m_session)
            return;
        m_cancelled.reset();
        Result<DocumentState> result = future.takeResult();
        if (!result) {
            finish(engineText(result.error().message));
            return;
        }
        if (m_session->document().isEditing())
            return; // the edit itself will end the mode
        m_setting = true;
        m_session->document().setPreview(std::move(result).value());
        m_setting = false;
        m_visible = m_session->document().hasPreview();
    });
}

void ColorwayPreview::placeBar()
{
    if (!m_bar || !m_canvas)
        return;
    m_bar->adjustSize();
    m_bar->move(std::max(0, (m_canvas->width() - m_bar->width()) / 2), 8);
    m_bar->show();
    m_bar->raise();
}

bool ColorwayPreview::eventFilter(QObject* watched, QEvent* event)
{
    // A new drawing surface (GPU or CPU) is added on top of the bar.
    if (watched == m_canvas && (event->type() == QEvent::Resize || event->type() == QEvent::ChildAdded))
        QMetaObject::invokeMethod(this, &ColorwayPreview::placeBar, Qt::QueuedConnection);
    return QObject::eventFilter(watched, event);
}

} // namespace loom::ui
