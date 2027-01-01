// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#pragma once
#include <QCoreApplication>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>

inline QString tesseractExecutable ()
{
#ifdef Q_OS_WIN
    const auto file = QCoreApplication::applicationDirPath () + "/Tools/OCR/tesseract.exe";
    if ( QFileInfo ( file ).isFile () )
        return file;
#endif
    return QStandardPaths::findExecutable ( "tesseract" );
}

inline void startTesseract ( QProcess* process, const QString& engine, const QString& language )
{
#ifdef Q_OS_WIN
    if ( engine == QCoreApplication::applicationDirPath () + "/Tools/OCR/tesseract.exe" )
    {
        // Keep model paths relative so non-ASCII portable folders work with the CLI.
        process->setWorkingDirectory ( QFileInfo ( engine ).absolutePath () );
        auto env = QProcessEnvironment::systemEnvironment ();
        env.insert ( "TESSDATA_PREFIX", "tessdata" );
        process->setProcessEnvironment ( env );
    }
#endif
    process->start ( engine, { "stdin", "stdout", "-l", language, "--psm", "6", "tsv" } );
}

// Never let QProcess teardown report an error to a half-destroyed widget.
// Keep the process alive until the asynchronous kill has been reaped.
inline void cancelToolProcess ( QProcess* process, QObject* receiver )
{
    if ( !process )
        return;
    process->disconnect ( receiver );
    if ( process->state () == QProcess::NotRunning )
    {
        process->deleteLater ();
        return;
    }
    process->setParent ( QCoreApplication::instance () );
    QObject::connect ( process, &QProcess::finished, process, &QObject::deleteLater );
    QObject::connect (
        process,
        &QProcess::errorOccurred,
        process,
        [ process ] ( QProcess::ProcessError error )
        {
            if ( error == QProcess::FailedToStart )
                process->deleteLater ();
        }
    );
    if ( process->state () == QProcess::Starting )
        QObject::connect ( process, &QProcess::started, process, &QProcess::kill );
    process->kill ();
}
