#pragma once

#include <windows.h>
#include <string>
#include <vector>

// EPL byte array layout: { length, data* }
struct EplByteSet
{
    int Length;
    unsigned char* Data;
};

inline bool EplByteSetValid(const EplByteSet* bs)
{
    return bs && bs->Length > 0 && bs->Data;
}

inline std::string EplStrOrEmpty(const char* s)
{
    return s ? std::string(s) : std::string();
}

inline int EplIntOrDefault(int v, int def)
{
    return v == 0 ? def : v;
}

inline void EplWriteText(char* eplText, const std::string& gbk)
{
    if (!eplText)
        return;
    if (gbk.empty())
    {
        eplText[0] = '\0';
        return;
    }
    lstrcpynA(eplText, gbk.c_str(), 4096);
}

inline std::vector<std::string> SplitButtons(const char* buttons, const char* defaultBtn)
{
    std::vector<std::string> out;
    std::string src = EplStrOrEmpty(buttons);
    if (src.empty())
        src = defaultBtn;

    size_t start = 0;
    while (start <= src.size())
    {
        size_t pos = src.find("&&", start);
        std::string part = (pos == std::string::npos)
            ? src.substr(start)
            : src.substr(start, pos - start);
        if (!part.empty())
            out.push_back(part);
        if (pos == std::string::npos)
            break;
        start = pos + 2;
    }
    return out;
}
