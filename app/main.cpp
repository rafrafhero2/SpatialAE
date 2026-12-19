#include "Application/Application.h"

#include <QtQml/QQmlExtensionPlugin>

// The RAF3D.UI QML module is linked statically; make its plugin available.
Q_IMPORT_QML_PLUGIN(RAF3D_UIPlugin)

int main(int argc, char *argv[])
{
    return raf3d::app::Application::run(argc, argv);
}
