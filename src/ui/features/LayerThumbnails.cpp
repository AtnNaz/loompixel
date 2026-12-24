#include "ui/features/LayerThumbnails.h"

#include "application/Background.h"
#include "core/Logger.h"
#include "layers/LayerPixels.h"


#include <cstring>
#include <exception>
#include <string>
#include <utility>
#include <vector>

namespace loom::ui {
namespace {

bool sameTiles(const TileGrid& a, const TileGrid& b)
{
    if (a.size() != b.size())
        return false;
    for (int y = 0; y < a.rows(); ++y) {
        for (int x = 0; x < a.columns(); ++x) {
            if (a.tileData({x, y}) != b.tileData({x, y}))
                return false;
        }
    }
    return true;
}

QImage toImage(const PixelImage& pixels)
{
    QImage image(pixels.size.width, pixels.size.height, QImage::Format_RGBA8888);
    for (int y = 0; y < pixels.size.height; ++y)
        std::memcpy(image.scanLine(y), pixels.row(y), static_cast<std::size_t>(pixels.size.width) * sizeof(Rgba8));
    return image;
}

} // namespace

LayerThumbnails::LayerThumbnails(QObject* parent) : QObject(parent), m_shown(std::make_shared<const Shown>())
{
    m_delay.setSingleShot(true);
    m_delay.setInterval(150);
    connect(&m_delay, &QTimer::timeout, this, &LayerThumbnails::update);
}

void LayerThumbnails::setSession(DocumentSession* session)
{
    if (session == m_session)
        return;
    m_session = session;
    m_shown = std::make_shared<const Shown>();
    m_running = false;
    ++m_generation;
    m_delay.stop();
    if (session)
        update();
}

void LayerThumbnails::schedule()
{
    if (m_session && !m_delay.isActive())
        m_delay.start();
}

void LayerThumbnails::update()
{
    if (!m_session)
        return;
    if (m_running || m_session->document().isEditing()) {
        m_delay.start(); // after the stroke, not during it
        return;
    }
    struct Update {
        std::shared_ptr<const Shown> shown;
        std::vector<std::pair<LayerId, QImage>> images;
    };
    Shown current;
    for (const Layer& layer : m_session->document().state().layers)
        current.emplace(layer.id, layer.pixels);
    m_running = true;
    auto work = [current = std::move(current), before = std::move(m_shown)]() mutable {
        Update result;
        try {
            for (const auto& [id, pixels] : current) {
                const auto old = before->find(id);
                if (old == before->end() || !sameTiles(old->second, pixels))
                    result.images.emplace_back(id, toImage(layerThumbnail(pixels, {kSize, kSize})));
            }
            result.shown = std::make_shared<const Shown>(std::move(current));
        } catch (const std::exception& e) {
            log::warning("layers", std::string("thumbnails: ") + e.what());
        }
        return result;
    };
    m_shown = std::make_shared<const Shown>();
    runInBackground(QThreadPool::globalInstance(), this, std::move(work), [this, generation = m_generation](const Update& result) {
        if (generation != m_generation)
            return;
        m_running = false;
        if (result.shown)
            m_shown = result.shown;
        for (const auto& [id, image] : result.images)
            Q_EMIT ready(id, image);
    });
}

} // namespace loom::ui
