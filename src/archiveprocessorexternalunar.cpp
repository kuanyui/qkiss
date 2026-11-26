/**************************************************************************
* QKiSS - A modern implementation of KiSS (Kisekae) viewer in Qt 6.
*
* Copyright (C) 2024 - 2025 ono ono (kuanyui) <azazabc123@gmail.com>
*
* This program is free software: you can redistribute it and/or modify
* it under the terms of the GNU General Public License as published by
* the Free Software Foundation, either version 3 of the License, or
* (at your option) any later version.
*
* This program is distributed in the hope that it will be useful,
* but WITHOUT ANY WARRANTY; without even the implied warranty of
* MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
* GNU General Public License for more details.
*
* You should have received a copy of the GNU General Public License
* along with this program.  If not, see <http://www.gnu.org/licenses/>.
**************************************************************************/

#include "archiveprocessorexternalunar.h"
#include "configfile.h"
#include "extractorsandbox.h"
#include "logging.h"

#include <QCoreApplication>
#include <QDirIterator>
#include <QTemporaryDir>
using namespace Qt::Literals::StringLiterals;

#define argn(num) arg(QString::number(num))

ArchiveProcessorExternalUnar::ArchiveProcessorExternalUnar(QObject *parent) :
    AbstractArchiveProcessor{parent},
    m_process{new QProcess(this)}
{
    // NOTE: Due to indentation bug of QtCreator so move this shit into here instead of ctor member initializer list...
    connect(m_process, &QProcess::finished, this, &ArchiveProcessorExternalUnar::onQProcessFinished);
    connect(m_process, &QProcess::readyReadStandardOutput, this, &ArchiveProcessorExternalUnar::onQProcessStdout);
    connect(m_process, &QProcess::errorOccurred, this, &ArchiveProcessorExternalUnar::onQProcessErrorOccurred);
}

ArchiveProcessorExternalUnar::~ArchiveProcessorExternalUnar()
{
}

AbstractArchiveProcessor::Info ArchiveProcessorExternalUnar::info() const
{
    return Info {
        .id = QKiSS::LzhDecompressorBackend::ExternalUnarProcess,
        .name = tr("Unar (Unarchiver)"),
        .summary = tr("An extractor specially focused on archives of old formats containing non UTF-8 encoding file names."),
        .lzhCompatibility = tr("Pretty Good"),
        .installation = tr("External program; manual installation is needed."),
        .osSupport = tr("Originally developed for macOS, also available on most of Linux distros. Supports Windows"),
        .diskOperation = tr("All extractions will do writing operations to disk; may shorten the lifespan of SSD."),
        .website = tr("<a href=\"https://theunarchiver.com/command-line\">Official Site</a>, <a href='https://github.com/MacPaw/unar'>Source Code</a>.")
    };
}

bool ArchiveProcessorExternalUnar::checkAvailability()
{
    QProcess p {};
    const QString program = getUnarProgram();
    ExtractorSandbox::setupSandbox(&p, program, QString());
    p.start(program, {"-h"});
    p.waitForFinished();
    switch (p.error()) {
        case QProcess::ProcessError::FailedToStart:    // `unar` never ran (e.g. `unar` is not installed, or sandbox failed): its exit code means nothing.
            qkWarning.noquote() << tr("Unar could not startup: %1").arg(p.errorString()); return false;
        case QProcess::ProcessError::Crashed:
            qkWarning.noquote() << tr("Unar crashed: %1").arg(p.errorString()); return false;
        case QProcess::ProcessError::Timedout:    // After calling `QProcess::waitForFinished()`, waiting for finished but no response for 30 seconds.
            qkWarning.noquote() << tr("Unar is timeout: %1").arg(p.errorString()); return false;   // return immediately, so the lifetime of local variable QProcess ends.
        case QProcess::ProcessError::ReadError:  break;    // This doesn't end `unar`.
        case QProcess::ProcessError::WriteError:  break;   // This doesn't end `unar`.
        case QProcess::ProcessError::UnknownError: break;   // This is not really an error.
    }
    if (p.exitCode() != 0) {    // truely returned by the program `unar` itself
        QStringList reasons;
        if (p.error() != QProcess::UnknownError) { reasons << p.errorString(); }   // Qt-recognizable error reason (includes translations)
        reasons << QString::fromLocal8Bit(p.readAllStandardError()).trimmed();  // stderr message outputted by process
        reasons.removeAll(QString());  // remove empty strings
        if (reasons.isEmpty()) { reasons << tr("(No error message outputted by Unar)"); }
        qkWarning.noquote() << tr("Unar exited with exit code %1: %2").arg(p.exitCode()).arg(reasons.join(": "));
        return false;
    }
    return true;
}

QFuture<std::shared_ptr<ExtractedRawFilesMap> > ArchiveProcessorExternalUnar::extractFileAsPromise(const QString &lzhOrCnfFilePath)
{
    m_tmpDir = std::make_unique<QTemporaryDir>(generateTempDirPath());
    std::shared_ptr<QPromise<std::shared_ptr<ExtractedRawFilesMap>>> promise = std::make_shared<QPromise<std::shared_ptr<ExtractedRawFilesMap>>>();
    QFuture<std::shared_ptr<ExtractedRawFilesMap>> future = promise->future();
    QFileInfo fileInfo {lzhOrCnfFilePath};
    QString fileName = fileInfo.fileName();

    promise->start();

    if (!checkAvailability()) {
        qkCritical.noquote() << tr("External program Unar is not installed or not found.");
        promise->setException(std::make_exception_ptr(
                                  std::runtime_error("External program Unar is not installed or not found.")
                                  ));
        promise->finish();
        return future;    // ATTENTION: Remember to return here, to avoid the double-free or use-after-free of promise.
    }

    QObject::connect(this, &ArchiveProcessorExternalUnar::extractFail, [promise, fileName](QString compressedFilePath, QString errMsg) {
        Q_UNUSED(compressedFilePath);
        qkCritical.noquote() << errMsg;
        qkCritical.noquote() << tr("Extracting LZH file \"%1\" failed. Abort.").arg(fileName);
        promise->setException(std::make_exception_ptr(
                                  std::runtime_error("Process failed with exit code: %1"_L1.arg(errMsg).toStdString())
                                  ));
        promise->finish();    // NOTE: when `QPromise::finish()`, the `QFuture::onFailed()` will be executed immediately.
    });
    QObject::connect(this, &ArchiveProcessorExternalUnar::extractSuccess, [promise, fileName, this]() {
        std::shared_ptr<QMap<QString, QByteArray>> extractedRawFiles = getAllFileRawContentsInTmpDirRecursively();
        qkSuccess.noquote() << tr("LZH file \"%1\" is extracted successfully. Got %2 file(s) in it").arg(fileName).arg(extractedRawFiles->size());
        promise->addResult(extractedRawFiles);
        promise->finish();     // NOTE: when `QPromise::finish()`, the `QFuture::then()` will be executed immediately.
    });
    qkInfo.noquote() << tr("Trying to extract LZH file \"%1\" via Unar...").arg(fileName);
    // NOTE: `QProcess::start()` can emit `QProcess::errorOccurred(QProcess::FailedToStart)` BEFORE `fork()`
    startUnarProcessToExtractLzh(lzhOrCnfFilePath);
    return future;
}

const char *ArchiveProcessorExternalUnar::getEncodingParam()
{
    ConfigFile &cfg = ConfigFile::instance();
    switch (cfg.encoding()) {
        case QKiSS::Encoding::SJIS: return "Shift_JIS";
        case QKiSS::Encoding::EUC_JP: return "EUC-JP";
        case QKiSS::Encoding::UTF8: return "EUC-JP";
        case QKiSS::Encoding::ASCII: return "EUC-JP";
        default: return "Shift_JIS";
    }
}

QString ArchiveProcessorExternalUnar::getUnarProgram()
{
#ifdef Q_OS_WIN
    // Some DLLs files are conflicted with the DLLs used by qkiss (for example `zlib1.dll`), so `unar.exe` and its DLLs are in a child folder `unar/`.
    const QString unarExePath = QCoreApplication::applicationDirPath() + "/unar/unar.exe";
    if (QFileInfo::exists(unarExePath)) { return unarExePath; }
#endif
    // - Linux: the `unar` of the distro.
    // - Linux AppImage: `main.cpp` puts the folder of its own `unar` first in PATH.
    // - macOS: `main.cpp` puts `qkiss.app/Contents/Helpers/` first in PATH. We put the binary of `unar` under it.
    return QStringLiteral("unar");
}


bool ArchiveProcessorExternalUnar::startUnarProcessToExtractLzh(const QString &lzhFilePath)
{
    if (!QFileInfo::exists(lzhFilePath)) {
        emit extractFail(m_archiveFilePath, tr("Archive file path '%1' doesn't exist, abort.").arg(lzhFilePath));
        return false;
    }
    m_elapsedTimer.start();
    m_archiveFilePath = lzhFilePath;
    m_buffer.clear();
    const QString program = getUnarProgram();
    ExtractorSandbox::setupSandbox(m_process, program, lzhFilePath, m_tmpDir->path());
    m_process->start(program,
                     {
                        "-no-directory",
                        "-output-directory", m_tmpDir->path(),
                        "-encoding", getEncodingParam(),
                        lzhFilePath
                     });
    return true;
}

void ArchiveProcessorExternalUnar::onQProcessFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
    Q_UNUSED(exitCode);
    qkInfo << "onQProcessFinished" << exitStatus << exitCode;
    m_elapsedTimer.start();
    if (exitStatus == QProcess::CrashExit) {
        emit extractFail(m_archiveFilePath, "Extract failed.");
        return;
    }
    if (!m_tmpNestedLzhFilePath.isEmpty()) {
        bool ok = QFile(m_tmpNestedLzhFilePath).remove();
        m_tmpNestedLzhFilePath.clear();
        if (!ok) {
            emit extractFail(m_archiveFilePath, "Extract failed");
            return;
        }
    }
    m_tmpNestedLzhFilePath = getNextUnextractedLzhPath();   // FIXME: Remember to delete this file after extracted.
    if (!m_tmpNestedLzhFilePath.isEmpty()) {
        startUnarProcessToExtractLzh(m_tmpNestedLzhFilePath);
    } else {
        emit extractSuccess(m_archiveFilePath);
    }
    return;
}

void ArchiveProcessorExternalUnar::onQProcessErrorOccurred(QProcess::ProcessError error)
{
    switch (error) {
    case QProcess::FailedToStart:    // Unar never ran, so `finished` will not emit.
        emit extractFail(m_archiveFilePath, m_process->errorString()); return;
    // ATTENTION: Do NOT emit `extractFail` in the following cases, only the first emitting of extractFail will trigger a valid `promise->finish()`
    case QProcess::Crashed:
    case QProcess::Timedout:     // Never emitted. `m_process` never calls `QProcess::waitForFinished`
    case QProcess::WriteError:   // Never emitted. Nothing will be written into Unar.
    case QProcess::ReadError:    // Unar process is still running (won't be killed or something.).
    case QProcess::UnknownError: // Never emitted.
        return;
    }
}

void ArchiveProcessorExternalUnar::onQProcessStdout(){
    QByteArray ba = m_process -> readAllStandardOutput();
    qkDebug << "[DEBUG][Unar]" << QString::fromUtf8(ba);
}

QStringList ArchiveProcessorExternalUnar::getAllFileNamesInTmpDirRecursively() {
    QStringList fin;
    QDirIterator it(m_tmpDir->path(), QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        QString filePath = it.next();
        fin.append(filePath);
    }
    return fin;
}

std::shared_ptr<QMap<QString, QByteArray> > ArchiveProcessorExternalUnar::getAllFileRawContentsInTmpDirRecursively()
{
    std::shared_ptr<QMap<QString, QByteArray>> extractedRawFiles = std::make_shared<QMap<QString, QByteArray>>();
    QDirIterator it (m_tmpDir->path(), QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        QString filePath = it.next();
        QFileInfo fileInfo {filePath};
        QString fileName = fileInfo.fileName();
        QFile file(filePath);
        if (file.open(QIODevice::ReadOnly)) {
            QByteArray content = file.readAll();
            extractedRawFiles->insert(fileName, content);
            file.close();
        } else {
            qkWarning << "Failed to open file:" << file.errorString();
        }
    }
    return extractedRawFiles;
}

QString ArchiveProcessorExternalUnar::getNextUnextractedLzhPath()
{
    QDirIterator it (m_tmpDir->path(), QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        QString filePath = it.next();
        if (filePath.endsWith(".LZH", Qt::CaseInsensitive)) {
            return filePath;
        }
    }
    return "";
}
