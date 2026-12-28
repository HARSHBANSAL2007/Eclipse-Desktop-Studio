#pragma once

namespace music_source {
inline std::wstring Lower(std::wstring_view text) {
    std::wstring lower(text);
    CharLowerBuffW(lower.data(),static_cast<DWORD>(lower.size()));
    return lower;
}

inline std::wstring_view FileName(std::wstring_view id) {
    const auto at=id.find_last_of(L"\\/");
    return at==id.npos?id:id.substr(at+1);
}

inline bool Listed(std::wstring_view list,std::wstring_view id,std::wstring_view name) {
    for(size_t start=0;start<list.size();) {
        const auto separator=list.find_first_of(L",;\t\r\n",start);
        auto item=list.substr(start,separator==list.npos?list.size()-start:separator-start);
        const auto first=item.find_first_not_of(L' ');
        if(first!=item.npos) {
            item.remove_prefix(first);
            item=item.substr(0,item.find_last_not_of(L' ')+1);
            if(item==id || item==FileName(id) || item==name) return true;
        }
        if(separator==list.npos) break;
        start=separator+1;
    }
    return false;
}

inline bool Browser(std::wstring_view id) {
    constexpr std::wstring_view browsers[]{L"chrome",L"msedge",L"microsoft edge",L"firefox",L"brave",L"opera",L"vivaldi",L"arc.exe",L"chromium"};
    return std::any_of(std::begin(browsers),std::end(browsers),[&](auto browser){return id.find(browser)!=id.npos;});
}

inline bool Social(std::wstring_view text) {
    constexpr std::wstring_view labels[]{L"whatsapp",L"instagram",L"voice message",L"voice note",L"voice recording",L"incoming call",L"messenger",L"tiktok",L"snapchat"};
    return std::any_of(std::begin(labels),std::end(labels),[&](auto label){return text.find(label)!=text.npos;});
}

// GSMTC identifies the publishing application and media type. It provides no browser URL.
inline int Rank(const MusicPolicy& policy,std::wstring_view id,std::wstring_view player,
                std::wstring_view title,std::wstring_view artist,std::wstring_view album,int kind) {
    if(title.empty() || kind>1) return 0;
    const auto source=Lower(id),name=Lower(player);
    if(Social(source) || Social(Lower(title)) || Social(Lower(artist)) || Listed(policy.block,source,name)) return 0;
    const bool browser=Browser(source);
    if(browser && policy.hideBrowsers) return 0;
    const auto file=FileName(source);
    if(file==L"spotify" || file==L"spotify.exe" || file.starts_with(L"spotifyab.spotifymusic_")) return 4;
    constexpr std::wstring_view known[]{L"applemusic.exe",L"appleinc.applemusic_",L"musicbee.exe",L"foobar2000.exe",
        L"tidal.exe",L"deezer.exe",L"amazon music.exe",L"winamp.exe"};
    if(std::any_of(std::begin(known),std::end(known),[&](auto playerId){return file==playerId || (playerId.ends_with(L'_') && file.starts_with(playerId));})) return 3;
    if(Listed(policy.allow,source,name) && !artist.empty() && (!browser || kind==1)) return 2;
    if(kind==1 && !artist.empty() && !album.empty() && (browser || file.starts_with(L"microsoft.zunemusic_"))) return 1;
    return 0;
}
}
