#include <QApplication>
#include "MainWindow.h"
#include "Piel.h"

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName("Untrunc GUI");
    QApplication::setOrganizationName("OpenAI Prototype");

    // La piel se aplica ANTES de crear la ventana. Al reves, los widgets nacen con la
    // paleta vieja y los que se pintan solos —TimelineWidget lee palette() en su
    // paintEvent— se quedan con ella hasta el primer repintado: la ventana abre a medio
    // tenir y no hay forma de adivinar por que.
    aplicaPiel(app, pielGuardada());

    MainWindow window;
    window.show();

    return app.exec();
}
