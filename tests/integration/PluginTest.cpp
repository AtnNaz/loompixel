#include "plugins/PluginManager.h"

#include "document/Document.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include <gtest/gtest.h>

using namespace loom;
using namespace Qt::StringLiterals;

TEST(Plugins, ExampleIsFoundLoadedAndWorks)
{
    const QList<PluginDescription> found = PluginManager::scan(QStringLiteral(LOOM_EXAMPLE_PLUGINS));
    ASSERT_EQ(found.size(), 1);
    EXPECT_EQ(found[0].id, u"scanlines"_s);
    EXPECT_EQ(found[0].version, u"1.0"_s);
    ASSERT_TRUE(found[0].problem.isEmpty()) << found[0].problem.toStdString();

    // Never destroyed: the registry below keeps functions of the plug-in.
    static PluginManager manager;
    auto loaded = manager.load(found[0]);
    ASSERT_TRUE(loaded.ok()) << loaded.error().message;
    ASSERT_EQ(loaded.value().operations.size(), 1u);
    ASSERT_EQ(loaded.value().exporters.size(), 1u);
    EXPECT_EQ(loaded.value().exporters[0]->id(), "scanlines.raw");
    OperationRegistry registry;
    registry.add(loaded.value().operations[0]);

    Document document(DocumentState::create({10, 10}, {100, 200, 50, 255}));
    const auto result = registry.run("scanlines.darken", document.snapshot(), {{"every", std::int64_t{3}}, {"amount", 0.5}});
    ASSERT_TRUE(result.ok()) << result.error().message;
    ASSERT_TRUE(document.apply(result.value(), "Plug-in"));
    EXPECT_EQ(document.activeLayer()->pixels.pixel(4, 2), (Rgba8{50, 100, 25, 255}));
    EXPECT_EQ(document.activeLayer()->pixels.pixel(4, 3), (Rgba8{100, 200, 50, 255}));
    EXPECT_FALSE(registry.run("scanlines.darken", document.snapshot(), {{"every", std::int64_t{1}}}).ok());
}

TEST(Plugins, OtherFilesAreReportedAndNotLoaded)
{
    const QTemporaryDir directory;
    const QString path = directory.filePath(u"not-a-plugin.dll"_s);
    QFile file(path);
    ASSERT_TRUE(file.open(QIODevice::WriteOnly));
    file.write("nothing");
    file.close();
    const PluginDescription description = PluginManager::describe(path);
    EXPECT_FALSE(description.problem.isEmpty());
    PluginManager manager;
    EXPECT_FALSE(manager.load(description).ok());
    EXPECT_TRUE(PluginManager::scan(directory.filePath(u"missing"_s)).isEmpty());
}
