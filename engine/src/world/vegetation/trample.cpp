#include "poligon/world/trample.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sstream>

#include "poligon/core/fatal_error.h"
#include "poligon/core/save_file.h"

namespace poligon {

TrampleMap::TrampleMap(float size, int resolution) : size_(size), resolution_(resolution) {
    if (size <= 0.0f || resolution < 2 || resolution > 4096) {
        FatalError("TrampleMap: the size must be above zero and the resolution from 2 to 4096");
    }
    cell_ = size / static_cast<float>(resolution);
    values_.assign(static_cast<size_t>(resolution) * static_cast<size_t>(resolution), 0.0f);
    origin_ = glm::dvec2(-static_cast<double>(size) * 0.5);
}

void TrampleMap::Recenter(const glm::dvec2& center) {
    // The new corner, in whole cells, so values keep their place on the land.
    const glm::dvec2 wanted = center - glm::dvec2(static_cast<double>(size_) * 0.5);
    const double cell = static_cast<double>(cell_);
    const int shift_x = static_cast<int>(std::floor((wanted.x - origin_.x) / cell + 0.5));
    const int shift_z = static_cast<int>(std::floor((wanted.y - origin_.y) / cell + 0.5));
    if (shift_x == 0 && shift_z == 0) {
        return;
    }
    if (remember_) {
        // Cells about to leave the grid are put away.
        for (int z = 0; z < resolution_; ++z) {
            for (int x = 0; x < resolution_; ++x) {
                const float value = values_[static_cast<size_t>(z) * static_cast<size_t>(resolution_) + static_cast<size_t>(x)];
                const int to_x = x - shift_x;
                const int to_z = z - shift_z;
                if (value > 0.0f && (to_x < 0 || to_z < 0 || to_x >= resolution_ || to_z >= resolution_)) {
                    remembered_[{origin_cell_.first + x, origin_cell_.second + z}] = {value, recovered_total_};
                }
            }
        }
    }
    std::vector<float> moved(values_.size(), 0.0f);
    for (int z = 0; z < resolution_; ++z) {
        const int from_z = z + shift_z;
        if (from_z < 0 || from_z >= resolution_) {
            continue;
        }
        for (int x = 0; x < resolution_; ++x) {
            const int from_x = x + shift_x;
            if (from_x >= 0 && from_x < resolution_) {
                moved[static_cast<size_t>(z) * static_cast<size_t>(resolution_) + static_cast<size_t>(x)] =
                    values_[static_cast<size_t>(from_z) * static_cast<size_t>(resolution_) + static_cast<size_t>(from_x)];
            }
        }
    }
    values_ = std::move(moved);
    origin_ += glm::dvec2(static_cast<double>(shift_x), static_cast<double>(shift_z)) * cell;
    origin_cell_.first += shift_x;
    origin_cell_.second += shift_z;
    if (remember_ && !remembered_.empty()) {
        // Cells that came back get their values, less what they recovered meanwhile.
        for (auto it = remembered_.begin(); it != remembered_.end();) {
            const std::int64_t x = it->first.first - origin_cell_.first;
            const std::int64_t z = it->first.second - origin_cell_.second;
            if (x >= 0 && z >= 0 && x < resolution_ && z < resolution_) {
                const float value = it->second.first - static_cast<float>(recovered_total_ - it->second.second);
                values_[static_cast<size_t>(z) * static_cast<size_t>(resolution_) + static_cast<size_t>(x)] = std::max(value, 0.0f);
                it = remembered_.erase(it);
            } else {
                ++it;
            }
        }
    }
    ++version_;
}

void TrampleMap::Trample(const glm::dvec2& position, float radius, float amount) {
    if (radius <= 0.0f || amount <= 0.0f) {
        return;
    }
    const glm::vec2 local((position - origin_) / static_cast<double>(cell_));
    const float reach = radius / cell_;
    const int first_x = std::max(static_cast<int>(std::floor(local.x - reach)), 0);
    const int last_x = std::min(static_cast<int>(std::ceil(local.x + reach)), resolution_ - 1);
    const int first_z = std::max(static_cast<int>(std::floor(local.y - reach)), 0);
    const int last_z = std::min(static_cast<int>(std::ceil(local.y + reach)), resolution_ - 1);
    bool changed = false;
    for (int z = first_z; z <= last_z; ++z) {
        for (int x = first_x; x <= last_x; ++x) {
            const float distance = glm::length(glm::vec2(static_cast<float>(x) + 0.5f, static_cast<float>(z) + 0.5f) - local) / reach;
            if (distance >= 1.0f) {
                continue;
            }
            const float falloff = 1.0f - distance * distance;
            float& value = values_[static_cast<size_t>(z) * static_cast<size_t>(resolution_) + static_cast<size_t>(x)];
            value = std::min(value + amount * falloff, 1.0f);
            changed = true;
        }
    }
    if (changed) {
        ++version_;
    }
}

void TrampleMap::SetRememberOutside(bool remember) {
    remember_ = remember;
    if (!remember) {
        remembered_.clear();
    }
}

void TrampleMap::Recover(float amount) {
    if (amount <= 0.0f) {
        return;
    }
    recovered_total_ += static_cast<double>(amount);
    // Cells put away that have stood up fully meanwhile are forgotten.
    if (!remembered_.empty()) {
        for (auto it = remembered_.begin(); it != remembered_.end();) {
            if (static_cast<double>(it->second.first) <= recovered_total_ - it->second.second) {
                it = remembered_.erase(it);
            } else {
                ++it;
            }
        }
    }
    bool changed = false;
    for (float& value : values_) {
        if (value > 0.0f) {
            value = std::max(value - amount, 0.0f);
            changed = true;
        }
    }
    if (changed) {
        ++version_;
    }
}

float TrampleMap::GetValue(const glm::dvec2& position) const {
    const glm::vec2 local((position - origin_) / static_cast<double>(cell_));
    const int x = static_cast<int>(std::floor(local.x));
    const int z = static_cast<int>(std::floor(local.y));
    if (x < 0 || z < 0 || x >= resolution_ || z >= resolution_) {
        return 0.0f;
    }
    return values_[static_cast<size_t>(z) * static_cast<size_t>(resolution_) + static_cast<size_t>(x)];
}

GroundMap TrampleMap::GetGroundMap() const {
    GroundMap map;
    map.values = GetBytes().data();
    map.resolution = resolution_;
    map.corner = origin_;
    map.size = size_;
    map.version = version_;
    return map;
}

const std::vector<std::uint8_t>& TrampleMap::GetBytes() const {
    if (bytes_version_ != version_) {
        bytes_.resize(values_.size());
        for (size_t i = 0; i < values_.size(); ++i) {
            bytes_[i] = static_cast<std::uint8_t>(std::lround(values_[i] * 255.0f));
        }
        bytes_version_ = version_;
    }
    return bytes_;
}

namespace {

std::string FormatTrample(double value) {
    char buffer[40];
    std::snprintf(buffer, sizeof(buffer), "%.17g", value);
    return buffer;
}

template <typename T>
bool ParseTrample(const std::string& text, T& value) {
    const std::from_chars_result parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    return parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size() && !text.empty();
}

} // namespace

std::string TrampleMap::SaveState() const {
    std::string text = "poligon-trample 1\n";
    text += "grid " + FormatTrample(size_) + " " + std::to_string(resolution_) + "\n";
    text += "origin " + FormatTrample(origin_.x) + " " + FormatTrample(origin_.y) + "\n";
    text += "origin_cell " + std::to_string(origin_cell_.first) + " " + std::to_string(origin_cell_.second) + "\n";
    text += "recovered " + FormatTrample(recovered_total_) + "\n";
    text += std::string("remember ") + (remember_ ? "1" : "0") + "\n";
    text += "values " + EncodeBase64(values_.data(), values_.size() * sizeof(float)) + "\n";
    for (const auto& [cell, kept] : remembered_) {
        text += "remembered " + std::to_string(cell.first) + " " + std::to_string(cell.second) + " " + FormatTrample(kept.first) + " " +
                FormatTrample(kept.second) + "\n";
    }
    return text;
}

bool TrampleMap::LoadState(const std::string& text, std::string& error) {
    std::istringstream stream(text);
    std::string line;
    int number = 0;
    const auto fail = [&](const std::string& reason) {
        error = "trample state, line " + std::to_string(number) + ": " + reason;
        return false;
    };
    glm::dvec2 origin{0.0};
    std::pair<std::int64_t, std::int64_t> origin_cell{0, 0};
    double recovered = 0.0;
    bool remember = false;
    std::vector<float> values;
    std::map<std::pair<std::int64_t, std::int64_t>, std::pair<float, double>> remembered;
    bool has_grid = false;
    bool has_values = false;
    while (std::getline(stream, line)) {
        ++number;
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        std::istringstream line_words(line);
        std::vector<std::string> w;
        for (std::string word; line_words >> word;) {
            w.push_back(word);
        }
        if (w.empty()) {
            continue;
        }
        if (number == 1) {
            if (line != "poligon-trample 1") {
                return fail("expected \"poligon-trample 1\"");
            }
            continue;
        }
        float size = 0.0f;
        int resolution = 0;
        if (w[0] == "grid" && w.size() == 3 && ParseTrample(w[1], size) && ParseTrample(w[2], resolution)) {
            if (size != size_ || resolution != resolution_) {
                return fail("saved by a map of " + w[1] + " m and " + w[2] + " cells; this one has " + FormatTrample(size_) + " m and " +
                            std::to_string(resolution_));
            }
            has_grid = true;
        } else if (w[0] == "origin" && w.size() == 3 && ParseTrample(w[1], origin.x) && ParseTrample(w[2], origin.y)) {
        } else if (w[0] == "origin_cell" && w.size() == 3 && ParseTrample(w[1], origin_cell.first) && ParseTrample(w[2], origin_cell.second)) {
        } else if (w[0] == "recovered" && w.size() == 2 && ParseTrample(w[1], recovered)) {
        } else if (w[0] == "remember" && w.size() == 2 && (w[1] == "0" || w[1] == "1")) {
            remember = w[1] == "1";
        } else if (w[0] == "values" && w.size() == 2) {
            std::vector<std::uint8_t> bytes;
            if (!DecodeBase64(w[1], bytes) || bytes.size() != values_.size() * sizeof(float)) {
                return fail("expected the grid's cells as base64 floats");
            }
            values.resize(values_.size());
            std::memcpy(values.data(), bytes.data(), bytes.size());
            has_values = true;
        } else if (w[0] == "remembered" && w.size() == 5) {
            std::pair<std::int64_t, std::int64_t> cell;
            std::pair<float, double> kept;
            if (!ParseTrample(w[1], cell.first) || !ParseTrample(w[2], cell.second) || !ParseTrample(w[3], kept.first) || !ParseTrample(w[4], kept.second)) {
                return fail("expected \"remembered X Z VALUE RECOVERED\"");
            }
            remembered[cell] = kept;
        } else {
            return fail("unknown or wrong line \"" + line + "\"");
        }
    }
    if (!has_grid || !has_values) {
        return fail("expected a grid and its values");
    }
    origin_ = origin;
    origin_cell_ = origin_cell;
    recovered_total_ = recovered;
    remember_ = remember;
    values_ = std::move(values);
    remembered_ = std::move(remembered);
    ++version_;
    return true;
}

} // namespace poligon
