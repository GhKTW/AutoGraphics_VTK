#include "ui/MainWindow.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QTimer>
#include <QSurfaceFormat>
#include <QVTKOpenGLNativeWidget.h>

int main(int argc, char* argv[])
{
    // Intel OIDN would pick the integrated GPU (SYCL), which cannot read the host buffers VTK
    // hands over; the CPU device works everywhere.
    if (qEnvironmentVariableIsEmpty("OIDN_DEFAULT_DEVICE"))
        qputenv("OIDN_DEFAULT_DEVICE", "cpu");

    QApplication app(argc, argv);
    QSurfaceFormat::setDefaultFormat(QVTKOpenGLNativeWidget::defaultFormat());

    QCommandLineParser parser;
    parser.addPositionalArgument("file", "STL / OBJ / FBX file to open");
    parser.addOption({"render", "Start in render mode"});
    parser.addOption({"set", "Render options, e.g. shadows=0,ssao=1,env=1,az=40,el=50", "options"});
    parser.addOption({"cam", "Camera position: azimuth,elevation in degrees, optional zoom (> 1 = closer)", "az,el[,zoom]"});
    parser.addOption({"size", "Window size in pixels", "w,h"});
    parser.addOption({"save", "Save the view as PNG and quit", "png"});
    parser.addOption({"move", "With --save: capture the normal (move) view instead of render mode"});
    parser.addOption({"scale", "Image scale for --save (default 1)", "n", "1"});
    parser.addOption({"delay", "Seconds to wait before saving (default 6)", "s", "6"});
    parser.process(app);

    MainWindow window;
    if (parser.isSet("size"))
    {
        const QStringList wh = parser.value("size").split(',');
        if (wh.size() == 2)
            window.resize(wh[0].toInt(), wh[1].toInt());
    }
    window.show();

    const QStringList files = parser.positionalArguments();
    if (!files.isEmpty())
        window.loadFile(files.first());

    if (parser.isSet("set"))
        window.setRenderOptions(parser.value("set"));

    if (parser.isSet("cam"))
    {
        const QStringList ae = parser.value("cam").split(',');
        if (ae.size() >= 2)
            window.setCameraAngles(ae[0].toDouble(), ae[1].toDouble(), ae.size() >= 3 ? ae[2].toDouble() : 1.0);
    }

    if (parser.isSet("render") || (parser.isSet("save") && !parser.isSet("move")))
        QTimer::singleShot(600, &window, [&window]() { window.setRenderMode(true); });

    if (parser.isSet("save"))
    {
        const QString path = parser.value("save");
        const int scale = parser.value("scale").toInt();
        const int delayMs = static_cast<int>(parser.value("delay").toDouble() * 1000.0);
        QTimer::singleShot(delayMs, &app, [&window, &app, path, scale]()
        {
            const bool ok = window.saveImageTo(path, scale);
            app.exit(ok ? 0 : 2);
        });
    }

    return app.exec();
}
