#include "Application/Application.h"

#include <QtQml/QQmlExtensionPlugin>

// The SpatialAe.UI QML module is linked statically; make its plugin available.
Q_IMPORT_QML_PLUGIN(SpatialAe_UIPlugin)

int main(int argc, char *argv[])
{
    return spatialae::app::Application::run(argc, argv);
}
