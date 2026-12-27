#include "gui/Languages.h"

#include <QCoreApplication>
#include <QLibraryInfo>
#include <QLocale>
#include <QTranslator>

#include <algorithm>
#include <memory>

// Resources of a static library must be registered, from outside of any namespace.
static void registerResources()
{
    Q_INIT_RESOURCE(translations);
    Q_INIT_RESOURCE(resources);
}

namespace usk {
namespace {
QString g_current = QStringLiteral("en");
}

const QList<Language>& Languages::all()
{
    static const QList<Language> languages{
        {QStringLiteral("en"), QStringLiteral("English")},
        {QStringLiteral("fr"), QStringLiteral("Français")},
        {QStringLiteral("de"), QStringLiteral("Deutsch")},
        {QStringLiteral("nl"), QStringLiteral("Nederlands")},
        {QStringLiteral("es"), QStringLiteral("Español")},
        {QStringLiteral("it"), QStringLiteral("Italiano")},
        {QStringLiteral("pt"), QStringLiteral("Português")},
        {QStringLiteral("id"), QStringLiteral("Bahasa Indonesia")},
        {QStringLiteral("zh_TW"), QStringLiteral("繁體中文")},
        {QStringLiteral("ja"), QStringLiteral("日本語")},
        {QStringLiteral("ru"), QStringLiteral("Русский")},
        {QStringLiteral("ko"), QStringLiteral("한국어")},
    };
    return languages;
}

QString Languages::current()
{
    return g_current;
}

void Languages::apply(const QString& code)
{
    static std::unique_ptr<QTranslator> application;
    static std::unique_ptr<QTranslator> toolkit;
    registerResources();
    application.reset(); // The destructor also uninstalls the translator.
    toolkit.reset();
    const bool known = std::ranges::any_of(all(), [&code](const auto& language) { return language.code == code; });
    g_current = known ? code : QStringLiteral("en");
    QLocale::setDefault(QLocale(g_current));
    if (g_current == QLatin1String("en")) {
        return;
    }
    toolkit = std::make_unique<QTranslator>();
    // Standard buttons. Missing files only leave these buttons in English.
    const auto directory = QLibraryInfo::path(QLibraryInfo::TranslationsPath);
    if (toolkit->load("qtbase_" + g_current, directory) ||
        (g_current == "pt" && toolkit->load("qtbase_pt_BR", directory))) {
        QCoreApplication::installTranslator(toolkit.get());
    }
    application = std::make_unique<QTranslator>();
    if (application->load(QStringLiteral(":/i18n/usb-swiss-knife_") + g_current)) {
        QCoreApplication::installTranslator(application.get());
    } else {
        qWarning("The translation %s is missing.", qPrintable(g_current));
    }
}

} // namespace usk
