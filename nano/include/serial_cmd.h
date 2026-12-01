#pragma once
#include <Arduino.h>

// Typed serial commands for the Nano sketches (the serial monitor, 115200 baud). Collects
// characters until Enter, however slowly they arrive, and never blocks:
//
//   static SerialCmd cmd;
//   if (cmd.poll()) { if (cmd.is("status")) ...; else if (cmd.starts("on ")) cmd.arg(3) ... }
//
// The line is trimmed and lowercased; a bare Enter is ignored, and a line longer than 32
// characters is cut off.
class SerialCmd {
public:
    // True once a whole line is in; it stays readable until the next poll().
    bool poll() {
        if (done_) { len_ = 0; done_ = false; }
        while (Serial.available()) {
            const char c = Serial.read();
            if (c == '\n' || c == '\r') {
                if (len_ == 0) continue;            // empty line, or the '\n' of a CRLF
                while (len_ > 0 && buf_[len_ - 1] == ' ') len_--;
                buf_[len_] = 0;
                if (len_ == 0) continue;
                done_ = true;
                return true;
            }
            if (len_ == 0 && c == ' ') continue;    // leading spaces
            if (len_ < sizeof buf_ - 1) buf_[len_++] = (c >= 'A' && c <= 'Z') ? c + ('a' - 'A') : c;
        }
        return false;
    }

    const char* line() const { return buf_; }
    bool is(const char* s) const     { return strcmp(buf_, s) == 0; }
    bool starts(const char* s) const { return strncmp(buf_, s, strlen(s)) == 0; }

    // The number starting at position i of the line (0 if there is none), and the one after it.
    long arg(uint8_t i) const          { return i < len_ ? atol(buf_ + i) : 0; }
    long arg2(uint8_t i) const {
        while (i < len_ && buf_[i] == ' ') i++;
        while (i < len_ && buf_[i] != ' ') i++;   // skip the first number
        return arg(i);
    }

private:
    char    buf_[33] = {};
    uint8_t len_  = 0;
    bool    done_ = false;
};
