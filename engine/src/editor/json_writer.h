#pragma once

#include <cstdio>
#include <cmath>
#include <string>
#include <vector>

#include "poligon/editor/commands.h"

namespace poligon {

// Writes JSON text piece by piece; commas come by themselves.
class JsonWriter {
public:
    JsonWriter& BeginObject() { return Open('{'); }
    JsonWriter& EndObject() { return Close('}'); }
    JsonWriter& BeginArray() { return Open('['); }
    JsonWriter& EndArray() { return Close(']'); }
    JsonWriter& Key(const std::string& name) {
        Separate();
        text_ += JsonText(name) + ":";
        after_key_ = true;
        return *this;
    }
    JsonWriter& Text(const std::string& value) { return Raw(JsonText(value)); }
    JsonWriter& Bool(bool value) { return Raw(value ? "true" : "false"); }
    JsonWriter& Integer(long long value) { return Raw(std::to_string(value)); }
    JsonWriter& Number(double value) {
        if (!std::isfinite(value)) {
            return Raw("null");
        }
        char buffer[40];
        std::snprintf(buffer, sizeof(buffer), "%.17g", value);
        // The shortest text that reads back as the same number.
        for (int digits = 6; digits < 17; ++digits) {
            char shorter[40];
            std::snprintf(shorter, sizeof(shorter), "%.*g", digits, value);
            if (std::strtod(shorter, nullptr) == value) {
                return Raw(shorter);
            }
        }
        return Raw(buffer);
    }
    JsonWriter& Texts(const std::vector<std::string>& values) {
        BeginArray();
        for (const std::string& value : values) {
            Text(value);
        }
        return EndArray();
    }
    // JSON made elsewhere, as it is.
    JsonWriter& Raw(const std::string& json) {
        Separate();
        text_ += json;
        return *this;
    }
    const std::string& GetText() const { return text_; }

private:
    void Separate() {
        if (after_key_) {
            after_key_ = false;
        } else if (!text_.empty() && text_.back() != '{' && text_.back() != '[') {
            text_ += ',';
        }
    }
    JsonWriter& Open(char bracket) {
        Separate();
        text_ += bracket;
        return *this;
    }
    JsonWriter& Close(char bracket) {
        text_ += bracket;
        return *this;
    }

    std::string text_;
    bool after_key_ = false;
};

} // namespace poligon
