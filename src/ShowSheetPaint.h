// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card SHOW-BOARD (docs/commands/presentation_board.md, section 4): a page of a presentation's storyboard sheets drawn
// (core/ShowSheetLayout.h says where things go), the same for the preview and the PDF, and the PDF written.
#include <QImage>
#include <QString>
#include <functional>
#include <vector>

#include "core/ShowSheetLayout.h"

class QPainter;

inline constexpr double kSheetUnitsPerMm = 300.0 / 25.4;  // what a page is drawn in: 300 to the inch

// "6 s", "1 min 5 s".
QString showTimeText(double seconds);
QString showTransitionText(const std::string& transition);
QString showStopsText(int stops);  // "1 stop", "5 stops"

// `picture`: stop i's picture (null: an empty frame); `date` as it is written. `cut` gets the stops whose title or
// caption did not fit (it ends with "...").
void paintShowSheetPage(QPainter& p, const dn::render::Show& show, const dn::render::SheetLayout& layout, const dn::render::SheetOptions& options,
                        int page, const QString& date, const std::function<QImage(int stop)>& picture, std::vector<int>* cut);

// The whole PDF. Written beside the file and put in its place at the end: a failure leaves an older file as it was.
bool writeShowSheetPdf(const QString& path, const dn::render::Show& show, const dn::render::SheetOptions& options, const QString& date,
                       const std::function<QImage(int stop)>& picture, std::vector<int>* cut, QString* why);
