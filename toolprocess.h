// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#pragma once
#include <QCoreApplication>
#include <QProcess>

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
