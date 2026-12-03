#include <QSet>
#include "Utils.hpp"

#include <QFile>

#include <iostream>
using namespace std;

AsmFile readAssemblyFile(const QString &fileName)
{
	AsmFile asmF;
	QFile f(fileName);
	if (f.open(QFile::ReadOnly))
	{
		for (auto &&line : f.readAll().split('\n'))
			asmF.push_back(std::move(line));
		f.close();

//		for (const auto &l : assembly)
//		{
//			if (l.contains("section "))
//				break;
//			else if (l.startsWith("extern "))
//				externs += l.mid(7, l.length() - 7);
//		}

		QPair<QString, int> labelAndLineNumber = {QString(), -1}; //label, line
		for (int i = 0; i < asmF.size(); ++i)
		{
			const QByteArray &s = asmF[i];
			if (s.startsWith(";") /*&& s.count(';') == 1*/ && s.contains(" endp"))
			{
				QStringList lines;
				if (labelAndLineNumber.first.isEmpty())
					throw runtime_error("Variable \"labelAndLineNumber\" is empty");
				if (!s.contains(labelAndLineNumber.first.toLatin1()))
					throw runtime_error("Zła nazwa zakańczanej funkcji: " + labelAndLineNumber.first.toStdString() + " != " + s.mid(1).left(s.length() - 6).data());
				asmF.erase(asmF.begin() + labelAndLineNumber.second);
				--i;
				for (int j = labelAndLineNumber.second, k = j; j < i; ++j)
				{
					QByteArray line = asmF[k];
					asmF.erase(asmF.begin() + k);
					int semicolon = line.indexOf(';');
					if (semicolon > -1)
						line.remove(semicolon, line.length() - semicolon);
					line = line.simplified();
					line.replace(", ", ",");
					if (line.isEmpty() || line == "nop" || line == "wait")
						continue;
					lines += line;
				}
				if (!lines.isEmpty())
				{
					const QString &last = lines.constLast();
					if (!last.startsWith("jmp ") && !last.startsWith("ret") && last != "call ExitProcess_wrap" && !last.startsWith('%'))
						cerr << "Incorrect subroutine ending: " + labelAndLineNumber.first.toStdString() << endl;
				}
				asmF.erase(asmF.begin() + labelAndLineNumber.second);
				asmF.subroutines.append({labelAndLineNumber.first, lines});
				i = labelAndLineNumber.second;
				labelAndLineNumber.first.clear();
				labelAndLineNumber.second = -1;
			}
			else if (!s.startsWith(';') && s.endsWith(";SUBROUTINE"))
			{
				if (!labelAndLineNumber.first.isEmpty() || labelAndLineNumber.second > -1)
					throw runtime_error("Variable \"labelAndLineNumber\" is not empty");
				const int colon = s.indexOf(':');
				if (colon > -1)
				{
					labelAndLineNumber.first = s.left(colon);
					labelAndLineNumber.second = i;
				}
			}
		}

		labelAndLineNumber = {QString(), -1};
		for (int i = 0; i < asmF.size(); ++i) //Wyrzucanie jumpów do switchy i wczytywanie ich do tablicy
		{
			QByteArray s = asmF[i];
			int semicolonIdx = s.indexOf(';');
			if (semicolonIdx > -1)
				s.remove(semicolonIdx, s.length() - semicolonIdx);
			s = s.simplified();
			int colonIdx = s.indexOf(':');
			if (colonIdx > -1)
			{
				if (labelAndLineNumber.second > -1)
				{
					QString jumptable = "static const void *const " + labelAndLineNumber.first + "[] = {\n\t";
					for (int j = labelAndLineNumber.second, k = j; j < i; ++j)
					{
						QByteArray line = asmF[k].simplified();
						asmF.erase(asmF.begin() + k);
						if (line.startsWith(';') || line.isEmpty())
							continue;
						line.remove(0, 3);
						if (line.startsWith("loc_"))
							line.prepend("&&");
						else if (line == "0")
							line = "nullptr";
						jumptable += "\t" + line + ",\n\t";
					}
					asmF.jumptables += {jumptable + "};", QString()};
					i = labelAndLineNumber.second;
				}
				if (s.startsWith("off_") && s.contains("dd loc_"))
				{
					labelAndLineNumber.first = s.mid(0, colonIdx);
					labelAndLineNumber.second = i;
					s.remove(0, colonIdx + 2);
					asmF[i] = s;
				}
				else
					labelAndLineNumber = {QString(), -1};
			}
			else if (labelAndLineNumber.second > -1)
			{
				asmF[i] = s;
			}
		}

		for (const auto &s : asmF.subroutines)
		{
			for (const auto &l : s.second)
			{
				const int colon = l.indexOf(':');
				if (colon > -1)
				{
					const QString label = l.mid(0, colon);
					for (auto &t : asmF.jumptables)
					{
						if (t.second.isEmpty() && t.first.contains(label))
						{
							t.second = s.first;
							break;
						}
					}
				}
			}
		}
	}
	return asmF;
}

QByteArray getVariables(const AsmFile &asmF)
{
	QSet<QString> subroutineNames;
	for (const auto &sub : asmF.subroutines)
		subroutineNames.insert(sub.first);

	const auto interpretTimes = [](QByteArray &line) {
		quint32 mul = 1;
		if (line.startsWith("times "))
		{
			line.remove(0, 6);
			int idx = line.indexOf(' ');
			if (idx < 0)
				throw runtime_error("\"times\" value error");
			QByteArray val = line.mid(0, idx);
			int base = 10;
			if (val.endsWith("h"))
			{
				val.chop(1);
				base = 16;
			}
			mul = val.toUInt(nullptr, base);
			line.remove(0, idx + 1);
		}
		return mul;
	};

	QByteArray bssAndDataLabels;

	/* BSS labels */
	bssAndDataLabels += "struct packed NfsBss {\n\tint8_t\n\t";
	{
		const QByteArray structName = "_bss";
		QByteArray defines;
		quint32 bytes = 0;
		quint32 allBytes = 0;
		QString label, prevLabel;
		const auto addCVar = [&structName, &bssAndDataLabels, &label, &prevLabel, &bytes, &allBytes, &defines] {
			if (!label.isEmpty())
			{
				const quint32 modulo4 = allBytes % 4;
				if (modulo4 != 0 && (label.startsWith("flt_") || label.startsWith("dbl_") || label == "dword_5A179C"))
				{
					const quint32 bytesAlign = 4 - modulo4;
					bssAndDataLabels += label + "_align[" + QString::number(bytesAlign) + "],\n\t";
					allBytes += bytesAlign;
				}
				bssAndDataLabels += label + "[" + QString::number(bytes) + "],\n\t";
				defines += "#define " + label + " ((int8_t *)&" + structName + "." + label + ")\n";
				allBytes += bytes;
			}
		};
		for (auto it = find(asmF.begin(), asmF.end(), "section .bss") + 1, itEnd = asmF.end(); it != itEnd; ++it)
		{
			auto line = *it;
			line = line.simplified();
			if (line.isEmpty())
				continue;
			int colonIdx = line.indexOf(':');
			if (colonIdx > -1)
			{
				addCVar();
				bytes = 0;
				prevLabel = label;
				label = line.mid(0, colonIdx);
				line = line.remove(0, colonIdx + 2);
			}
			quint32 mul = interpretTimes(line);
			switch (line[1])
			{
			case 'b':
				bytes += mul;
				break;
			case 'w':
				bytes += mul * 2;
				break;
			case 'd':
				bytes += mul * 4;
				break;
			case 'q':
				bytes += mul * 8;
				break;
			}
		}
		addCVar();
		bssAndDataLabels.chop(3);
		bssAndDataLabels += ";\n\n" + defines + "\n};\n"
			"#ifdef NFS_GUEST_ARENA\n"
			"#define _bss (*(NfsBss *)NFS_BSS_ADDR)\n"
			"#else\n"
			"static NfsBss _bss alignas(4);\n"
			"#endif\n\n";
	}

	/* Data labels */
	bssAndDataLabels += "struct packed NfsData {\n";
	{
		const auto maybeConvertHex = [](QByteArray &v) {
			if (v.endsWith('h'))
			{
				v.chop(1);
				if (v.startsWith('0') && v.length() > 1)
					v.remove(0, 1);
			}
		};

		const QString structName = "_data";
		QString label;
		QList<QPair<QByteArray, char>> values;
		QByteArray initialization, defines;
		quint32 allBytes = 0;

		const auto addCVar = [&structName, &label, &values, &bssAndDataLabels, &initialization, &defines, &allBytes, &subroutineNames] {
			if (!values.isEmpty())
			{
				bool hasPointers = false;
				for (auto &[v, type] : values)
				{
					if (type == 'p')
					{
						hasPointers = true;
						break;
					}
				}
				if (hasPointers)
				{
					for (auto &[v, type] : values)
					{
						switch (type)
						{
						case 'p':
						{
							int plusIdx = v.indexOf('+');
							if (plusIdx > -1)
							{
								if (v.endsWith('h'))
								{
									v.chop(1);
									if (v[++plusIdx] == '0')
										v.insert(plusIdx + 1, 'x');
									else
										v.insert(plusIdx, "0x");
								}
							}
							{
								int plus = v.indexOf('+');
								const QString base = QString::fromLatin1(plus > -1 ? v.left(plus) : v);
								if (subroutineNames.contains(base))
								{
									if (plus > -1)
										throw runtime_error("Offset from function address is not supported");
									v = "GFN(" + v + ")";
								}
								else
								{
									v = "GADDR(" + v + ")";
								}
							}
							break;
						}
						case '4':
							if (v == "0x0")
							{
								v = "GNULL";
								type = 'p';
							}
							break;
						}
					}
				}

				quint32 modulo4 = allBytes % 4;
				if (modulo4 != 0 && (label.startsWith("flt_") || label.startsWith("dbl_")))
				{
					const quint32 bytesAlign = 4 - modulo4;
					bssAndDataLabels += "\tstruct packed {int8_t " + label + "_align[" + QString::number(bytesAlign) + "];};\n";
					initialization += "\t{}, /* align */\n";
					allBytes += bytesAlign;
				}

				bssAndDataLabels += "\tstruct packed {";

				quint32 varNum = 0, arrLen = 0;
				char lastType = 0;

				const auto flushField = [&lastType, &varNum, &arrLen, &bssAndDataLabels, &allBytes] {
					if (lastType == 0)
						return;
					switch (lastType)
					{
					case '1':
						bssAndDataLabels += "int8_t ";
						allBytes += arrLen;
						break;
					case '2':
						bssAndDataLabels += "int16_t ";
						allBytes += arrLen * 2;
						break;
					case '4':
						bssAndDataLabels += "int32_t ";
						allBytes += arrLen * 4;
						break;
					case 'f':
						bssAndDataLabels += "float ";
						allBytes += arrLen * 4;
						break;
					case 'd':
						bssAndDataLabels += "double ";
						allBytes += arrLen * 8;
						break;
					case 'p':
						bssAndDataLabels += "gptr_t ";
						allBytes += arrLen * 4;
						break;
					case 's':
						bssAndDataLabels += "char ";
						allBytes += arrLen;
						break;
					default:
						throw runtime_error("Unsupported type: " + string(1, lastType));
					}
					bssAndDataLabels += "x" + QString("%1").arg(varNum++, 2, 16, QChar('0')).toUpper() + ((arrLen > 1 || lastType == 's') ? QString("[%1];").arg(arrLen) : ";");
				};

				for (auto &[v, type] : values)
				{
					if (type == lastType)
					{
						++arrLen;
					}
					else
					{
						flushField();
						lastType = type;
						if (lastType == 's')
						{
							arrLen = v.length() - 2 + 1;

							int idx = 0;
							for (;;)
							{
								idx = v.indexOf(R"(\\)", idx);
								if (idx < 0)
									break;

								arrLen -= 1;
								idx += 2;
							}

							if (label == "binaryGameVersion")
								arrLen += 7; // For CPP version string

							flushField();
							lastType = 0;
						}
						arrLen = 1;
					}
				}
				flushField();

				defines += "#define " + label + " ((int8_t *)&" + structName + "." + label + ")\n";
				bssAndDataLabels += "} " + label + ";\n";

				initialization += "\t{";
				for (const auto &v : values)
					initialization += v.first + ",";
				initialization.chop(1);
				initialization += "}, /* " + label + " */" + "\n";
			}
		};

		const auto itText = find(asmF.begin(), asmF.end(), "section .text") + 1;
		const auto itBss = find(asmF.begin(), asmF.end(), "section .bss");
		for (auto it = itText; it != itBss; ++it)
		{
			auto line = *it;
			if (line.startsWith(';'))
				continue;
			if (!line.contains("'") || (line.indexOf(';') > -1 && line.indexOf("'") > line.indexOf(';')))
			{
				int semicolonIdx = line.indexOf(';');
				if (semicolonIdx > -1)
				{
					line.remove(semicolonIdx, line.length() - semicolonIdx);
					while (line.endsWith(' '))
						line.chop(1);
				}
			}
			if (line.isEmpty())
				continue;
			if (line.startsWith('\t'))
				line.remove(0, 1);

			if (line.startsWith("section "))
				continue;

			int colonIdx = line.indexOf(':');
			if (colonIdx > -1 && (line.indexOf('\'') < 0 || line.indexOf('\'') > colonIdx))
			{
				addCVar();
				values.clear();
				label = line.mid(0, colonIdx);
				line = line.remove(0, colonIdx + 2);
			}

			quint32 mul = interpretTimes(line);

			const char s = line[1];
			line.remove(0, 3);
			QList<QByteArray> vals;
			if (s != 'b' || !line.contains("'"))
			{
				vals = line.replace(" ", "").split(',');
				if (mul > 1 && vals.count() > 1)
					throw runtime_error("Bad \"times\" usage");
			}

			switch (s)
			{
			case 'b':
				if (!vals.isEmpty()) //only values
				{
					for (QByteArray v : vals)
					{
						maybeConvertHex(v);
						for (quint32 imul = 0; imul < mul; ++imul)
							values += {"0x" + v, '1'};
					}
				}
				else //contains string
				{
					if (mul > 1)
						throw runtime_error("String mustn't use \"times\"");

					if ((line.count('\'') % 2))
						throw runtime_error("Bad string");

					line.replace(R"(\)", R"(\\)");

					QByteArray str = "\"";
					QByteArray val;
					auto flushVal = [&] {
						if (val.isEmpty())
							return;

						maybeConvertHex(val);

						if (val != "0")
						{
							if (val.compare("A", Qt::CaseInsensitive) == 0)
							{
								str += "\\n";
							}
							else if (val.compare("D", Qt::CaseInsensitive) == 0)
							{
								str += "\\r";
							}
							else if (val.compare("27", Qt::CaseInsensitive) == 0)
							{
								str += "'";
							}
							else
							{
								throw runtime_error("Unsupported string data: " + val.toStdString());
							}
						}

						val.clear();
					};
					bool strIsOpen = false;
					for (auto c : as_const(line))
					{
						if (c == '\'')
						{
							strIsOpen = !strIsOpen;
							continue;
						}

						if (strIsOpen)
						{
							str += c;
						}
						else
						{
							if (c == ',')
							{
								flushVal();
								continue;
							}
							val += c;
						}
					}
					flushVal();
					str += "\"";

					values += {str, 's'};
				}
				break;
			case 'w': //only values
				for (QByteArray v : vals)
				{
					maybeConvertHex(v);
					for (quint32 imul = 0; imul < mul; ++imul)
						values += {"0x" + v, '2'};
				}
				break;
			case 'd': //value, float, pointer
				for (QByteArray v : vals)
				{
					if (v.contains('.'))
					{
						for (quint32 imul = 0; imul < mul; ++imul)
							values += {v + 'f', 'f'};
					}
					else
					{
						if (!QChar(v[0]).isDigit())
						{
							for (quint32 imul = 0; imul < mul; ++imul)
								values += {v, 'p'};
						}
						else
						{
							maybeConvertHex(v);
							for (quint32 imul = 0; imul < mul; ++imul)
								values += {"0x" + v, '4'};
						}
					}
				}
				break;
			case 'q': //only doubles
				for (const QByteArray &v : vals)
				{
					for (quint32 imul = 0; imul < mul; ++imul)
						values += {v, 'd'};
				}
				break;
			}
		}
		addCVar();

		bssAndDataLabels += "\n" + defines + "\n};\n"
			"#ifdef NFS_GUEST_ARENA\n"
			"#define NFS_DATA_ADDR (NFS_BSS_ADDR + NFS_PAGE_ALIGN(sizeof(NfsBss)))\n"
			"#define NFS_HEAP_OFFSET (NFS_DATA_ADDR - NFS_ARENA_BASE + NFS_PAGE_ALIGN(sizeof(NfsData)))\n"
			"#define _data (*(NfsData *)NFS_DATA_ADDR)\n"
			"#define NFS_DATA_INIT _data_init\n"
			"#else\n"
			"#define NFS_DATA_INIT _data\n"
			"#endif\n"
			"static NfsData NFS_DATA_INIT alignas(4) = {\n" + initialization + "};\n";
	}
	return bssAndDataLabels;
}

QString bitsStrfromSize(quint32 size, const QString &suffix)
{
	switch (size)
	{
		case 1:
			return "8" + suffix;
		case 2:
			return "16" + suffix;
		case 4:
			return "32" + suffix;
		case 8:
			return "64" + suffix;
		default:
			throw runtime_error("Unknown size: " + to_string(size));
	}
}

QByteArray &operator +=(QByteArray &arr, const QString &in)
{
	arr += in.toLatin1();
	return arr;
}
