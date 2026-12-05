// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorAnimation/AnimationShaderContract.h>
#include <PhosphorShaders/BaseUniforms.h>

#include <QRandomGenerator>

namespace PhosphorAnimationShaders::AnimationShaderContract {

float drawLegSeed(QRandomGenerator& generator)
{
    return PhosphorShaders::clampLegSeed(generator.generateDouble());
}

float drawLegSeed()
{
    return drawLegSeed(*QRandomGenerator::global());
}

} // namespace PhosphorAnimationShaders::AnimationShaderContract
