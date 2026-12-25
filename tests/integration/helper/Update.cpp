// Ends and has a package installed over a program, as LoomPixel does:
//     loom_update_helper <package> <.app or .exe>

#include "application/Updates.h"

#include <QCoreApplication>
#include <QStringList>

int main(int argc, char* argv[])
{
    const QCoreApplication application(argc, argv);
    const QStringList arguments = QCoreApplication::arguments();
    return arguments.size() == 3 && loom::installWhenClosed(arguments[1], arguments[2]) ? 0 : 1;
}
