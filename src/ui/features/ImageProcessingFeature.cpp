#include "image_processing/ImageOperations.h"
#include "ui/FeatureHost.h"
#include "ui/features/Features.h"

#include <QMenu>

#include <initializer_list>

namespace loom::ui {

void installImageProcessingFeature(FeatureHost& host)
{
    registerImageOperations(host.operations().registry());

    const std::initializer_list<std::initializer_list<const char*>> groups{
        {"image.brightnessContrast", "image.levels", "image.autoContrast", "image.colorCorrection", "image.greyscale",
         "image.invert"},
        {"image.median", "image.bilateral", "image.nonLocalMeans", "image.smooth", "image.sharpen"},
        {"image.removeSpecks", "image.majority", "image.threshold"},
        {"image.edges", "image.edgeStrength", "image.outlines"},
        {"image.removeBackground", "image.cutOut"},
        {"image.straighten", "image.cropToContent"},
    };
    for (const auto& group : groups) {
        host.menu(MenuId::Image)->addSeparator();
        for (const char* id : group)
            host.addOperationAction(MenuId::Image, id);
    }
}

} // namespace loom::ui
