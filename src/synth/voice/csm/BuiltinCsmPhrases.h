//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#pragma once

#include "CsmPhrase.h"

/**
 * @brief 内蔵の音素片（VOICE.dat）を Note 番号で選ぶ
 * @param note MIDI Note No. (0-127)。音素片の数で割った余りで選ぶ
 */
const CsmPhrase& GetBuiltinCsmPhrase(int note);
