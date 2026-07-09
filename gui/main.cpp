#include <QApplication>
#include "MainWindow.h"

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName("Untrunc GUI");
    QApplication::setOrganizationName("OpenAI Prototype");

    MainWindow window;
    window.show();

    return app.exec();
}
