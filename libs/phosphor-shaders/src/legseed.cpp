// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorShaders/BaseUniforms.h>

#include <QRandomGenerator>

namespace PhosphorShaders {

float drawLegSeed(QRandomGenerator& generator)
{
    return clampLegSeed(generator.generateDouble());
}

float drawLegSeed()
{
    return drawLegSeed(*QRandomGenerator::global());
}

} // namespace PhosphorShaders
