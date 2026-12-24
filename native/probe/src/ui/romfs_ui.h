// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 mainandmeasure and contributors. See LICENSE and NOTICE.
// romfsfix.h in the start screen: the repair at its start, what the player is told, the question when two folders fit.
#ifndef MKWMP_ROMFS_UI_H
#define MKWMP_ROMFS_UI_H
#include "../romfsfix.h"
#include "ui.h"

// Once per start screen, after mkwmp_ui_start. After a repair the start screen closes and opens again by itself (it
// reads the path at its own start only); where it cannot, the player is asked to.
RomfsFix mkwmp_romfs_start(const MkwUiApi *ui);
#endif
