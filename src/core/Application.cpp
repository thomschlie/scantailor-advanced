// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Application.h"

#include <config.h>

#include <QDir>
#include <QDirIterator>
#include <QFontDatabase>
#include <QImageReader>
#include <QTemporaryDir>

#include "OutOfMemoryHandler.h"

Application::Application(int& argc, char** argv) : QApplication(argc, argv), m_currentLocale("en") {
  liftImageAllocationLimit();
  initTranslations();
  initPortableVersion();
  loadFonts();
}

bool Application::notify(QObject* receiver, QEvent* e) {
  try {
    return QApplication::notify(receiver, e);
  } catch (const std::bad_alloc&) {
    OutOfMemoryHandler::instance().handleOutOfMemorySituation();
    return false;
  }
}

void Application::installLanguage(const QString& locale) {
  if (m_currentLocale == locale) {
    return;
  }

  if (m_translationsMap.find(locale) != m_translationsMap.end()) {
    bool loaded = m_translator.load(m_translationsMap[locale]);

    QCoreApplication::removeTranslator(&m_translator);
    QCoreApplication::installTranslator(&m_translator);

    m_currentLocale = (loaded) ? locale : "en";
  } else {
    QCoreApplication::removeTranslator(&m_translator);

    m_currentLocale = "en";
  }
}

const QString& Application::getCurrentLocale() const {
  return m_currentLocale;
}

std::list<QString> Application::getLanguagesList() const {
  std::list<QString> list{"en"};
  std::transform(m_translationsMap.begin(), m_translationsMap.end(), std::back_inserter(list),
                 [](const std::pair<QString, QString>& val) { return val.first; });
  return list;
}

void Application::initTranslations() {
#if QT_VERSION_MAJOR == 5 && QT_VERSION_MINOR < 14
  auto opt = QString::SkipEmptyParts;
#else
  auto opt = Qt::SkipEmptyParts;
#endif
  const QStringList translationDirs(QString::fromUtf8(TRANSLATION_DIRS).split(QChar(':'), opt));

  const QStringList languageFileFilter("scantailor_*.qm");
  for (const QString& path : translationDirs) {
    QDir dir = (QDir::isAbsolutePath(path)) ? QDir(path) : QDir::cleanPath(applicationDirPath() + '/' + path);
    if (dir.exists()) {
      QStringList translationFileNames = QDir(dir.path()).entryList(languageFileFilter);
      for (const QString& fileName : translationFileNames) {
        QString locale(fileName);
        locale.truncate(locale.lastIndexOf('.'));
        locale.remove(0, locale.indexOf('_') + 1);

        m_translationsMap[locale] = dir.absoluteFilePath(fileName);
      }
    }
  }
}

void Application::initPortableVersion() {
  m_portableConfigPath = findPortableConfigPath();
}

QString Application::findPortableConfigPath() {
  const QString portableConfigDirName = QString::fromUtf8(PORTABLE_CONFIG_DIR);
  if (portableConfigDirName.isEmpty()) {
    return QString();
  }

  const QDir portableConfigPath(QCoreApplication::applicationDirPath() + '/' + portableConfigDirName);
  if ((portableConfigPath.exists() && QTemporaryDir(portableConfigPath.absolutePath()).isValid())
      || (!portableConfigPath.exists() && portableConfigPath.mkpath("."))) {
    return portableConfigPath.absolutePath();
  }
  return QString();
}

void Application::liftImageAllocationLimit() {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
  // Qt 6 refuses to decode images that need more than QImageReader's default allocation
  // limit: 128 MiB up to Qt 6.5.1, 256 MiB from Qt 6.5.2 on (Qt calls them "MB" but counts
  // 1024 * 1024 bytes; sizes here are of the decoded 32-bit image). Under the lower limit an
  // A4 colour page at 600 dpi (133 MiB) is already above it; a 600-dpi colour scan of an open
  // book (e.g. 10015x7109 px, 272 MiB) is above both. Such a page failed to load without a
  // clear message, in the GUI and in batch.
  // Scans are trusted local input and their size is the point; lift the limit unless the
  // user set one with QT_IMAGEIO_MAXALLOC.
  if (qEnvironmentVariableIsEmpty("QT_IMAGEIO_MAXALLOC")) {
    QImageReader::setAllocationLimit(0);
  }
#endif
}

bool Application::hasWidgets() {
  return qobject_cast<QApplication*>(QCoreApplication::instance()) != nullptr;
}

void Application::loadFonts() {
  QDirIterator it(":/fonts");
  while (it.hasNext()) {
    QFontDatabase::addApplicationFont(it.next());
  }
}

bool Application::isPortableVersion() const {
  return !m_portableConfigPath.isNull();
}

const QString& Application::getPortableConfigPath() const {
  return m_portableConfigPath;
}
