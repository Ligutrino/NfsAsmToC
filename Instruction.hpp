#pragma once

#include "Utils.hpp"

struct Instruction
{
	struct Operand
	{
		QString getBitsStrFromSize() const;
		QString getName(bool isFloat = false) const;

		void repairName();

		QString name;
		quint32 size = 0;
	};

	static void repairOperandsSizes(Instruction::Operand operands[2]);

	Instruction(const QString &line);
	Instruction()
	{}

	bool isOK() const;

	QString label, rep, mnemonic;
	QList<Operand> operands;
};
