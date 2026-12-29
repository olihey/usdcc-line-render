// The renderer's pencil and paper with the paper in millimetres, for the programs here.
#pragma once

#include "core/style.h"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <sstream>
#include <string>

struct Lead
{
    double pixelsPerMm = 8.0;
    double grain = 0.22;  // mm
    double fine = double(usdcc_npr::Paper().fine);
    double touch = double(usdcc_npr::Pencil().touch), darkness = double(usdcc_npr::Pencil().darkness);
    double load = double(usdcc_npr::Pencil().load), soft = double(usdcc_npr::Pencil().soft), round = double(usdcc_npr::Pencil().round);
    int seed = 0;

    void apply(usdcc_npr::StyleSettings* settings) const
    {
        settings->line.medium = usdcc_npr::Medium::kPencil;
        settings->line.pencil = {float(touch), float(darkness), float(load), float(soft), float(round)};
        settings->paper.grain = float(grain * pixelsPerMm);
        settings->paper.fine = float(fine);
        settings->paper.seed = seed;
    }
};

// From "touch=0.5,grain=0.3". What is not named keeps its value.
inline Lead parseLead(const std::string& text)
{
    Lead lead;
    const std::map<std::string, double*> values = {
        {"ppmm", &lead.pixelsPerMm}, {"grain", &lead.grain}, {"fine", &lead.fine}, {"touch", &lead.touch},
        {"darkness", &lead.darkness}, {"load", &lead.load}, {"soft", &lead.soft}, {"round", &lead.round}};
    std::istringstream in(text);
    for (std::string item; std::getline(in, item, ',');)
    {
        const size_t split = item.find('=');
        const std::string value = split == std::string::npos ? "" : item.substr(split + 1);
        const auto found = values.find(item.substr(0, split));
        if (found != values.end())
            *found->second = std::atof(value.c_str());
        else if (item.substr(0, split) == "seed")
            lead.seed = std::atoi(value.c_str());
        else
            std::fprintf(stderr, "a pencil has no '%s'\n", item.c_str());
    }
    return lead;
}
