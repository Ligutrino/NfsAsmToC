#pragma once

#include <QStringList>
#include <QByteArray>

#include <deque>

struct AsmFile : public std::deque<QByteArray>
{
	QList<QPair<QString, QStringList>> subroutines; //label, code
	QList<QPair<QString, QString>> jumptables;
};
AsmFile readAssemblyFile(const QString &fileName);
QByteArray getVariables(const AsmFile &asmF);

QString bitsStrfromSize(quint32 size, const QString &suffix = "i");

QByteArray &operator +=(QByteArray &arr, const QString &in);
