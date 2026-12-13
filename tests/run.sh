#!/bin/sh
# The checks of the test build (Linux): music files, internet radio from a
# local ICY server, favourites, the list. Needs python3 and ffmpeg (for the
# test music). Screenshots go to build/test/*.png.
set -e
cd "$(dirname "$0")/.."
T=build/test
BIN=build/picoamp_test
rm -rf $T
mkdir -p $T/Music/Album $T/cfg/Radio
fail=0
check() {   # check <name> <output> <grep pattern>
    if printf '%s\n' "$2" | grep -q -- "$3"; then echo "ok   $1"; else echo "FAIL $1: wanted '$3'"; printf '%s\n' "$2" | sed 's/^/     /'; fail=1; fi
}

E='0.25*sin(2*PI*(110+55*floor(mod(t,4)))*t)*exp(-3*mod(t,0.5))+0.15*sin(2*PI*440*t)*(0.5+0.5*sin(2*PI*0.5*t))+0.08*sin(2*PI*2200*t)*lt(mod(t,0.25),0.05)+0.04*sin(2*PI*6000*t)'
ffmpeg -loglevel error -y -f lavfi -i "aevalsrc='$E|$E*0.8':s=44100:d=30" -c:a libmp3lame -b:a 192k \
    -metadata title="Sine Café Song" -metadata artist="Unit Tester" -id3v2_version 3 "$T/Music/01 Sine.mp3"
ffmpeg -loglevel error -y -f lavfi -i "aevalsrc='$E':s=22050:d=12" -ac 1 -c:a libmp3lame -b:a 64k \
    -metadata title="A very long title that is much longer than its place on the screen" "$T/Music/02 Long.mp3"
ffmpeg -loglevel error -y -f lavfi -i "aevalsrc='$E|$E':s=48000:d=4" "$T/Music/Album/Demo.wav"

PORT=18765
WEB=18766
python3 tests/icy_server.py $PORT "$T/Music/01 Sine.mp3" 192 &
SRV=$!
ffmpeg -loglevel error -y -f lavfi -i "testsrc=size=160x160:rate=1" -frames:v 1 -pix_fmt yuvj420p $T/logo.jpg
python3 tests/web_server.py $WEB http://localhost:$PORT/mid $T/logo.jpg > $T/web.log 2>&1 &
SRV2=$!
trap 'kill $SRV $SRV2 $SON $WEBAPP 2>/dev/null || true' EXIT
export PICOAMP_RB=http://localhost:$WEB PICOAMP_IPAPI=http://localhost:$WEB/ipapi PICOAMP_ITUNES=http://localhost:$WEB/itunes
export PICOAMP_METEO=http://localhost:$WEB/meteo PICOAMP_GEO=http://localhost:$WEB/geo
export PICOAMP_YAHOO=http://localhost:$WEB PICOAMP_YFEEDS=http://localhost:$WEB
export PICOAMP_LRCLIB=http://localhost:$WEB/lrclib
sleep 0.5
printf '#EXTM3U\r\n#EXTINF:-1,Local FM\r\nhttp://localhost:%d/stream.mp3\r\n#EXTINF:-1,Old SHOUTcast\r\nhttp://localhost:%d/icy\r\n#EXTINF:-1,Via PLS\r\nhttp://localhost:%d/list.pls\r\n#EXTINF:-1,AAC\r\nhttp://localhost:%d/aac\r\n#EXTINF:-1,Live\r\nhttp://localhost:%d/mid\r\n' \
    $PORT $PORT $PORT $PORT $PORT > $T/cfg/Radio/Test.m3u

run() { PICOAMP_CONFIG=$T/cfg PICOAMP_MUSIC=$PWD/$T/Music timeout 60 $BIN "$1" 2>&1; }

# the top of the list, then the music folder
out=$(run "wait 200; shot $T/root.png 3; key Down; key Enter; status; shot $T/music.png 3")
check "top list" "$out" "shot $T/root.png: ok"
[ -f $T/cfg/Radio/Stations.m3u ] && echo "ok   first start writes Radio/Stations.m3u" || { echo "FAIL Radio/Stations.m3u"; fail=1; }

# a file: tags, format, time, next, seek
sed -i "s|^folder = .*|folder = $PWD/$T/Music|" $T/cfg/picoamp.ini
out=$(run "key Down; key Down; key Enter; wait 2200; status; shot $T/playing.png 3; key .; wait 300; status; key N; wait 1200; status")
check "mp3 tags" "$out" "title='Sine Café Song' artist='Unit Tester'"
check "mp3 format" "$out" "rate=44100 ch=2 br=192"
check "plays" "$out" "state=1 elapsed=2/30"
check "seek +10" "$out" "elapsed=1[2-3]/30"
check "next track" "$out" "pl=2/2 .*title='A very long title"
check "mono 22 kHz" "$out" "rate=22050 ch=1 br=64"

# covers (V a third time): the tag's picture, a folder's cover.jpg, none
mkdir -p $T/Covers/Folder $T/Covers/Bare
ffmpeg -loglevel error -y -f lavfi -i testsrc=size=400x400:rate=1 -frames:v 1 -pix_fmt yuvj420p $T/pic.jpg
ffmpeg -loglevel error -y -f lavfi -i "aevalsrc='$E':s=44100:d=8" -i $T/pic.jpg -map 0 -map 1 -c:a libmp3lame -b:a 128k -c:v copy \
    -id3v2_version 3 -metadata title="Tagged" -metadata:s:v comment="Cover (front)" "$T/Covers/01 Tagged.mp3"
ffmpeg -loglevel error -y -f lavfi -i "aevalsrc='$E':s=44100:d=8" -c:a libmp3lame -b:a 128k "$T/Covers/Folder/Tune.mp3"
cp $T/pic.jpg $T/Covers/Folder/cover.jpg
cp "$T/Covers/Folder/Tune.mp3" "$T/Covers/Bare/Plain.mp3"
sed -i "s|^folder = .*|folder = $PWD/$T/Covers|; s|^view = .*|view = spectrum|" $T/cfg/picoamp.ini
out=$(run "key End; key Enter; wait 600; key V; key V; wait 200; page; shot $T/cover.png 3; key Home; key Down; key Enter; key Down; key Enter; wait 600; page; key BS; key Home; key Down; key Down; key Enter; key Down; key Enter; wait 600; page; key V; page")
check "cover: the tag's picture" "$out" "^page 0 cover=ready"
check "cover: no picture: a default one" "$(printf '%s\n' "$out" | sed -n 3p)" "^page 0 cover=ready"
check "cover: a folder's cover.jpg" "$(printf '%s\n' "$out" | sed -n 4p)" "^page 0 cover=ready"
check "cover: V goes on to the spectrum" "$(printf '%s\n' "$out" | sed -n 5p)" "^page 0\$"

# the radio: ICY titles, ICY 200 OK, .pls, an AAC station
sed -i "s|^folder = .*|folder = radio:Test.m3u|" $T/cfg/picoamp.ini
out=$(run "key Down; key Enter; wait 2500; status; shot $T/radio.png 3; key Down; key Enter; wait 2500; status; key Down; key Enter; wait 2500; status; key Down; key Enter; wait 1500; status; key Down; key Enter; wait 2500; status")
check "radio plays" "$out" "state=1 .*stream=1 buf=0.*title='Song [A-Za-z]* .* artist='Artist [A-Za-z]*' .*album='Local FM'"
check "ICY 200 OK" "$out" "state=1 .*album='Old SHOUTcast'"
check ".pls list" "$out" "state=1 .*album='Via PLS'"

# the help (? in the title bar, F1, ?) and the wheel on the volume
hw=$(run "click 244 4; page; key x; page; key F1; page; key F1; page; key ?; page; key Esc; status; click 200 188 wheelup; click 230 188 wheelup; status; click 170 188 wheeldown; status; list; click 100 170 wheeldown; list; quit")
check "help: the ? in the title bar" "$hw" "^page 0 help"
check "help: F1 opens and closes it" "$(printf '%s\n' "$hw" | sed -n 2,4p | tr '\n' ' ')" "page 0 page 0 help page 0 "
check "the wheel on VOL: louder" "$hw" "vol=90"
check "the wheel on VOL: softer" "$hw" "vol=85"
check "the wheel on the list: scrolls" "$hw" " >6 Local FM"
check "AAC refused" "$out" "err='AAC streams are not supported yet'"
check "joined mid-frame" "$out" "state=1 .*stream=1 buf=0.*album='Live'"

# the equalizer screen and the full screen pictures
sed -i "s|^folder = .*|folder = $PWD/$T/Music|" $T/cfg/picoamp.ini
out=$(run "key G; key Right; key Up; key Up; key Up; key Left; key Left; key Up; wait 50; shot $T/eq.png 3; key G; key Z; wait 300; shot $T/bars.png 3; key V; key V; wait 300; shot $T/plasma.png 3; key Z")
grep -q "^eq = 0,3,0,0,0" $T/cfg/picoamp.ini && echo "ok   equalizer: band 250 Hz +3" || { echo "FAIL equalizer"; grep "^eq" $T/cfg/picoamp.ini; fail=1; }
grep -q "^balance = 55" $T/cfg/picoamp.ini && echo "ok   balance" || { echo "FAIL balance"; grep "^balance" $T/cfg/picoamp.ini; fail=1; }
sed -i "s|^eq = .*|eq = 0,0,0,0,0|; s|^balance = .*|balance = 50|" $T/cfg/picoamp.ini
out=$(run "key End; key Enter; wait 800; key Z; key Left; wait 300; shot $T/fullcover.png 3; key Z")
check "full screen: the cover" "$out" "shot $T/fullcover.png: ok"
# F5: the covers sharp (their own pixels over the MSX's: the player's square, full screen whole); F5 again: as the MSX
out=$(run "key End; key Enter; wait 800; key V; key V; key F5; wait 200; page; key Z; key Left; wait 300; page; key Z; key F5; page; key V")
check "sharp covers: on the player (its square)" "$out" "^page 0 cover=ready sharp=player 8,48 80x80"
check "sharp covers: full screen (whole)" "$out" "^page 1 sharp=full 0,0 256x192"
check "sharp covers: F5 again: as the MSX" "$(printf '%s\n' "$out" | grep '^page 0' | tail -1)" "^page 0 cover=ready\$"
grep -q "^sharp = off" $T/cfg/picoamp.ini && echo "ok   sharp covers: kept (off)" || { echo "FAIL sharp covers: not kept"; grep "^sharp" $T/cfg/picoamp.ini; fail=1; }

# favourites: F adds, D removes
sed -i "s|^folder = .*|folder = radio:Test.m3u|" $T/cfg/picoamp.ini
out=$(run "key Home; key Down; key F; key BS; key Home; key Down; key Enter; wait 100; shot $T/favs.png 3")
grep -q "localhost:$PORT/stream.mp3" $T/cfg/Radio/Favourites.m3u && echo "ok   F adds a favourite" || { echo "FAIL favourite add"; fail=1; }
sed -i "s|^folder = .*|folder = radio:Favourites.m3u|" $T/cfg/picoamp.ini
printf '#EXTM3U\r\n#EXTINF:-1,One\r\nhttp://one/\r\n#EXTINF:-1,Two\r\nhttp://two/\r\n' >> $T/cfg/Radio/Favourites.m3u
out=$(run "key End; key CtrlUp; key CtrlUp; list")
check "favourites: move up" "$out" "6 Two = http://two/"
grep -A1 "localhost" $T/cfg/Radio/Favourites.m3u | head -1 >/dev/null
awk '/http/{print}' $T/cfg/Radio/Favourites.m3u | head -1 | grep -q "two" && echo "ok   favourites: order kept in the file" || { echo "FAIL favourites order"; cat $T/cfg/Radio/Favourites.m3u; fail=1; }
out=$(run "key Home; key Down; key D; key D; key D")
grep -q "localhost" $T/cfg/Radio/Favourites.m3u && { echo "FAIL favourite del"; fail=1; } || echo "ok   D removes it"

# a dropped .m3u lands in the Radio folder
printf '#EXTM3U\n#EXTINF:-1,Dropped\nhttp://localhost:%d/stream.mp3\n' $PORT > $T/Dropped.m3u
out=$(run "drop $PWD/$T/Dropped.m3u; wait 50")
[ -f $T/cfg/Radio/Dropped.m3u ] && echo "ok   a dropped list is added" || { echo "FAIL dropped list"; fail=1; }

# the station directory (Radio Browser): lists, a country, more stations, search
sed -i "s|^folder = .*|folder = radio:|" $T/cfg/picoamp.ini
out=$(run "key Home; key Down; key Down; key Enter; wait 400; list; key Down; key Down; key Enter; wait 2500; status; key BS; key Down; key Down; key Down; key Enter; wait 400; list; key Down; key Down; key Enter; wait 400; list; key BS; key BS; key Down; key Enter; key Down; key Down; key Down; key Down; key Down; key Down; key Down; key Down; key Down; key Enter; wait 400; key End; key Enter; wait 400; list; key /; type jazz; key Enter; wait 400; list; shot $T/search.png 3; key /; type zzz; key Enter; wait 400")
check "directory: top stations" "$out" "list /Internet radio/Top stations (6)"
check "directory: no AAC yet" "$out" "Station 4 = http"
printf '%s\n' "$out" | grep -q "An AAC one" && { echo "FAIL directory: AAC station listed"; fail=1; } || echo "ok   directory: AAC left out"
check "directory: a station plays" "$out" "state=1 .*album='Station 1'"
grep -q "click uuid-1" $T/web.log && echo "ok   directory: the play is counted" || { echo "FAIL directory click"; fail=1; }
check "directory: countries" "$out" "list /Internet radio/By country (3)"
check "directory: a country" "$out" "NPO Radio 1 = http"
check "directory: more stations" "$out" "list /Internet radio/By genre/Jazz (101)"
check "directory: search" "$out" "list /Internet radio/Search/jazz (3)"
check "directory: HLS left out" "$out" "Smooth Jazz 24 = http"

# a station's logo as its cover: asked for by its directory id, kept in Logos; a station without one
sed -i "s|^folder = .*|folder = radio:|" $T/cfg/picoamp.ini
out=$(run "key Home; key Down; key Down; key Enter; wait 400; key Down; key Down; key Enter; wait 1500; key V; key V; wait 1500; page; shot $T/logo.png 3; key V")
check "logo: the directory's station" "$out" "^page 0 cover=ready"
ls $T/cfg/Logos/*.img > /dev/null 2>&1 && echo "ok   logo: kept" || { echo "FAIL logo: not kept"; fail=1; }
n=$(grep -c "byuuid uuid-1" $T/web.log)
sed -i "s|^folder = .*|folder = radio:|" $T/cfg/picoamp.ini
out=$(run "key Home; key Down; key Down; key Enter; wait 400; key Down; key Down; key Enter; wait 1500; key V; key V; wait 300; page; key V")
check "logo: from the cache" "$out" "^page 0 cover=ready"
[ "$(grep -c "byuuid uuid-1" $T/web.log)" = "$n" ] && echo "ok   logo: not asked again" || { echo "FAIL logo: asked again"; fail=1; }
sed -i "s|^folder = .*|folder = radio:Test.m3u|" $T/cfg/picoamp.ini
out=$(run "key Down; key Enter; wait 1500; key V; key V; wait 1500; page; status")
check "logo: a station without one: a default picture" "$out" "^page 0 cover=ready"
grep -q "itunes Artist" $T/web.log && echo "ok   song: its cover asked for (iTunes)" || { echo "FAIL song: iTunes not asked"; fail=1; }
ls $T/cfg/Covers/*.img > /dev/null 2>&1 && echo "ok   song: a cover found and kept" || { echo "FAIL song: no cover kept"; ls $T/cfg/Covers; fail=1; }
ls $T/cfg/Covers/*.none > /dev/null 2>&1 && echo "ok   song: 'none' kept for a song without one" || { echo "FAIL song: none not kept"; fail=1; }
grep -q "byurl http://localhost:$PORT/stream.mp3" $T/web.log && echo "ok   logo: asked by its address" || { echo "FAIL logo: byurl"; fail=1; }
ls $T/cfg/Logos/*.none > /dev/null 2>&1 && echo "ok   logo: 'none' kept" || { echo "FAIL logo: none not kept"; fail=1; }
sed -i "s|^folder = .*|folder = radio:|" $T/cfg/picoamp.ini

# how many are kept (keepcovers 200): 215 old copies; a "none" note older than 30 days: asked again; the
# song's answer kept, the oldest go (down to 90 %)
for i in $(seq 1 215); do f=$T/cfg/Covers/old$(printf %03d $i).img; : > $f; touch -d @$((1577836800 + i * 60)) $f; done
for f in $T/cfg/Covers/*.none; do touch -d "40 days ago" "$f"; done
n=$(grep -c "itunes" $T/web.log)
sed -i "s|^folder = .*|folder = radio:Test.m3u|" $T/cfg/picoamp.ini
out=$(run "key Down; key Enter; wait 2500; status")
[ "$(grep -c "itunes" $T/web.log)" -gt "$n" ] && echo "ok   covers: a 'none' older than 30 days: asked again" || { echo "FAIL covers: an old 'none' not asked again"; fail=1; }
c=$(ls $T/cfg/Covers | wc -l)
[ "$c" -le 200 ] && [ "$c" -ge 175 ] && echo "ok   covers: at most 200 kept ($c)" || { echo "FAIL covers: $c kept"; fail=1; }
[ ! -e $T/cfg/Covers/old001.img ] && [ -e $T/cfg/Covers/old215.img ] && echo "ok   covers: the oldest went" || { echo "FAIL covers: not the oldest"; fail=1; }
rm -f $T/cfg/Covers/old*.img
sed -i "s|^folder = .*|folder = radio:|" $T/cfg/picoamp.ini

# the clock (place by IP, by name; sleep timer; alarm) and the weather
sed -i "s|^folder = .*|folder = radio:Test.m3u|" $T/cfg/picoamp.ini
out=$(run "key Down; key Enter; wait 1500; key C; wait 1200; page; shot $T/clock.png 3; key V; shot $T/analog.png 3; key O; key A; type 6:45w; key Enter; key L; type Sydney; key Enter; wait 600; key Down; key Enter; wait 800; page; key W; wait 300; page; shot $T/weather.png 3")
check "clock: the place by IP" "$out" "place='Utrecht, NL' weather='8.4 C Rain'"
check "clock: internet time" "$out" "(internet time)"
check "clock: sleep and alarm" "$out" "Sleep 15 min  Alarm 06:45 Mo-Fr"
check "clock: a place by name" "$out" "place='Sydney, Nova Scotia, CA'"
check "weather: now" "$out" "weather place='Sydney, Nova Scotia, CA' now=8.4 code=61 (Rain)"
check "weather: the days" "$out" "2026-11-08 Sun code=71 max=31 min=-62 rain=65%"
grep -q "^alarm_time = 06:45" $T/cfg/picoamp.ini && grep -q "^alarm_days = weekdays" $T/cfg/picoamp.ini && echo "ok   alarm kept in picoamp.ini" || { echo "FAIL alarm in ini"; fail=1; }

# the news: a feed by its address, the headlines, a story, its full article, the catalogue
out=$(run "key T; wait 100; key A; type http://localhost:$WEB/feeds/rss.xml; key Enter; wait 800; key End; key Enter; wait 800; page; shot $T/news.png 2; key Down; key Enter; key Enter; wait 1000; page; shot $T/article.png 2; key Esc; key F; key Right; key Enter; key Down; key Enter; wait 50; page; key T")
check "news: a feed by its address" "$out" "6 Test News = http://localhost:$WEB/feeds/rss.xml"
check "news: headlines newest first" "$out" "news headlines feed='Test News' state=2 stories=30"
check "news: entities" "$out" "Story 25 & more"
check "news: the full article" "$out" "| Paragraph 0 of the article 24."
printf '%s\n' "$out" | grep -q "Footer text\|Menu Home" && { echo "FAIL news: menus or footer in the article"; fail=1; } || echo "ok   news: no menus or footers"
check "news: from the catalogue" "$out" "7 BBC News, top stories = https://feeds.bbci.co.uk/news/rss.xml"
grep -q 'xmlUrl="http://localhost' $T/cfg/MyFeeds.opml && echo "ok   news: MyFeeds.opml" || { echo "FAIL MyFeeds.opml"; fail=1; }

# the markets: a list's prices, the order by percent, an index's members, the tape, a chart and its headlines
out=$(run "key \$; wait 1500; page; shot $T/markets.png 2; key Down; key Down; key Down; key Down; key I; wait 1500; page; key PgDn; page; key BS; page; key O; page; key O; key O")
check "markets: Europe's indices" "$out" "markets table region=Europe list='Indices' rows=20 state=2"
check "markets: AEX's price" "$out" "\^AEX AEX [0-9]"
check "markets: the tape" "$out" "tape: \^AEX,\^GDAXI,\^FTSE,\^FCHI story 0 & more +++"
check "markets: risers first" "$out" "list='Indices' rows=20 state=2 sort=1 sel=4"
check "markets: FTSE 100's members" "$out" "list='FTSE 100' rows=98 state=2"
check "markets: the next page" "$out" "rows=98 state=2 sort=0 sel=40 top=40"
check "markets: back to the list" "$out" "list='Indices' rows=20 state=2 sort=0 sel=4"
out=$(run "key \$; wait 1500; key Enter; wait 1500; page; shot $T/markets_chart.png 2; key Right; key Right; key Right; key Right; key Right; wait 1500; page; shot $T/markets_year.png 2; key T; wait 100; page; key Esc; page; key Left; key Left; key Left; key Left; key Left")
check "markets: the day's chart" "$out" "sym=\^AEX range=1D chart=2 points=33"
check "markets: its headlines" "$out" "head: \^AEX story 5 & more"
check "markets: a year" "$out" "range=1Y chart=2 points=255"
check "markets: the headlines in the news reader" "$out" "news headlines feed='Market news: AEX' state=2 stories=6"
check "markets: and back" "$out" "markets chart .* sym=\^AEX range=1Y"
grep -q "^region = europe" $T/cfg/picoamp.ini && grep -q "^range = 1d" $T/cfg/picoamp.ini && echo "ok   markets: picoamp.ini" || { echo "FAIL markets: picoamp.ini"; fail=1; }

# the pictures (I): the browser (folders and pictures only), one picture, the slideshow, the settings
mkdir -p $T/Pictures/Holiday
ffmpeg -loglevel error -y -f lavfi -i testsrc=size=1600x1200:rate=1 -frames:v 1 -pix_fmt yuvj420p $T/Pictures/a.jpg
ffmpeg -loglevel error -y -f lavfi -i smptebars=size=640x480:rate=1 -frames:v 1 -pix_fmt yuvj420p $T/Pictures/b.jpg
ffmpeg -loglevel error -y -f lavfi -i testsrc=size=300x900:rate=1 -frames:v 1 -pix_fmt yuvj420p $T/Pictures/c.jpg
cp $T/pic.jpg $T/Pictures/Holiday/d.jpg
echo text > $T/Pictures/notes.txt
export PICOAMP_PICTURES=$PWD/$T/Pictures
sed -i "s|^interval = .*|interval = 5|" $T/cfg/picoamp.ini
out=$(run "key I; wait 100; page; shot $T/pictures.png 3; key Down; key Enter; wait 1200; page; shot $T/picture.png 3; key Right; wait 1200; page; key x; key Space; key A; page; key A; key Home; key Enter; wait 200; page; key BS; key G; wait 1200; page; wait 5800; page; key x; key O; key O; key U; key I; page")
check "pictures: folders and pictures only, sorted" "$out" "pictures browse folder='$PWD/$T/Pictures' entries=4 folders=1 pictures=3"
check "pictures: one shows (SCREEN 8)" "$out" "pictures view .*shown=1 have=1"
check "pictures: Right: the next one" "$out" "pictures view .*shown=2 have=1"
check "pictures: A marks all" "$out" "pictures=3 marked=3"
check "pictures: a folder" "$out" "pictures browse folder='$PWD/$T/Pictures/Holiday' entries=1 folders=0 pictures=1"
check "pictures: the slideshow, then the next after its time" "$out" "pictures slideshow .*shown=1 have=1"
check "pictures: the slideshow goes on" "$out" "pictures slideshow .*shown=[23] have=1"
grep -q "^saver = 2" $T/cfg/picoamp.ini && grep -q "^pictures_shuffle = yes" $T/cfg/picoamp.ini && echo "ok   pictures: the screensaver's minutes and shuffle kept" || { echo "FAIL pictures settings"; grep "saver\|shuffle" $T/cfg/picoamp.ini; fail=1; }
# the screensaver: after a minute without a key (saver = 1), any key back
sed -i "s|^saver = .*|saver = 1|" $T/cfg/picoamp.ini
out=$(timeout 100 env PICOAMP_CONFIG=$T/cfg PICOAMP_MUSIC=$PWD/$T/Music $BIN "wait 58000; page; wait 3000; page; shot $T/saver.png 3; key x; page; quit" 2>&1)
check "screensaver: not yet" "$(printf '%s\n' "$out" | sed -n 1p)" "^page 0"
check "screensaver: after a minute" "$out" "pictures screensaver .*have=1"
check "screensaver: a key, back to the player" "$(printf '%s\n' "$out" | tail -1)" "^page 0"
sed -i "s|^saver = .*|saver = 0|" $T/cfg/picoamp.ini

# another program's music (the pretend player of the test build): its track, its picture, its keys,
# its volume, shuffle and repeat; then a file here: the player's own again
sed -i "s|^folder = .*|folder = |" $T/cfg/picoamp.ini
top=$(PICOAMP_FAKE_MEDIA="Spotify|x|y|z|1" PICOAMP_CONFIG=$T/cfg PICOAMP_MUSIC=$PWD/$T/Music timeout 60 $BIN "list" 2>&1)
check "follow: its entry at the top of the list" "$top" "8 Spotify & other players"
sed -i "s|^folder = .*|folder = $PWD/$T/Music|" $T/cfg/picoamp.ini
sed -i "s|^view = .*|view = cover|" $T/cfg/picoamp.ini
vol_before=$(sed -n 's/^volume = //p' $T/cfg/picoamp.ini)
export PICOAMP_FAKE_MEDIA="Spotify|Fake Song|Fake Artist|Fake Album|200" PICOAMP_FAKE_ART=$PWD/$T/logo.jpg
out=$(run "follow; wait 400; status; shot $T/follow.png 3; page; key Space; wait 300; status; key Space; key N; wait 300; status; key .; wait 300; status; key +; key H; key R; wait 300; status; key Down; key Down; key Enter; wait 1500; status")
unset PICOAMP_FAKE_MEDIA PICOAMP_FAKE_ART
check "follow: its track" "$out" "state=1 .*title='Fake Song' artist='Fake Artist' album='Fake Album' .*system=1 source='Spotify'"
check "follow: its picture" "$out" "cover=ready"
check "follow: Space pauses it" "$out" "state=2 .*title='Fake Song' .*system=1"
check "follow: N its next track" "$out" "state=1 .*title='Fake Song 2' .*system=1"
check "follow: > seeks in it" "$out" "elapsed=1[01]/200 .*title='Fake Song 2'"
check "follow: its volume, shuffle and repeat" "$out" "vol=55 .*system=1 source='Spotify' mode=3"
check "follow: a file here ends it" "$out" "title='Sine Café Song' .*system=0"
check "follow: and pauses the program" "$out" "pretend player: paused"
[ "$(sed -n 's/^volume = //p' $T/cfg/picoamp.ini)" = "$vol_before" ] && echo "ok   follow: the player's own volume kept" || { echo "FAIL follow: the player's volume changed"; fail=1; }

# the lyrics (L, from the stand-in for LRCLIB): a file's, synced (its one song, by its length), the line
# sung now, moved with [ ]; kept (not asked again); another program's (the search: the version of its
# length, synced), then an instrumental one
sed -i "s|^folder = .*|folder = $PWD/$T/Music|" $T/cfg/picoamp.ini
out=$(run "key Down; key Down; key Enter; wait 300; key L; wait 2400; shot $T/lyrics.png 3; page; key [; key [; key [; key [; page; key 0; key Esc; page")
check "lyrics: a file's, synced, the line sung now" "$out" "lyrics state=synced lines=6 at=1 line='Second line, a rather long one"
check "lyrics: [ takes them 2 s back" "$out" "lyrics state=synced lines=6 at=0 line='First line'"
check "lyrics: ESC back" "$(printf '%s\n' "$out" | tail -1)" "^page 0"
asked=$(grep -c "lrclib get Unit Tester" $T/web.log)
out=$(run "key Down; key Down; key Enter; wait 300; key L; wait 200; page")
check "lyrics: kept" "$out" "lyrics state=synced lines=6"
[ "$(grep -c "lrclib get Unit Tester" $T/web.log)" = "$asked" ] && echo "ok   lyrics: not asked again" || { echo "FAIL lyrics: asked again"; fail=1; }
out=$(run "key Down; key Down; key Enter; wait 300; key L; wait 300; key R; wait 400; page; key Down; key Down; key Down; key Enter; page")
[ "$(grep -c "lrclib get Unit Tester" $T/web.log)" -gt "$asked" ] && echo "ok   lyrics: R looks again" || { echo "FAIL lyrics: R did not look again"; fail=1; }
check "lyrics: Enter: the line in the middle is sung now" "$out" "lyrics state=synced lines=6 at=2 line='Caf"
export PICOAMP_FAKE_MEDIA="Spotify|Fake Song|Fake Artist|Fake Album|200"
out=$(run "follow; wait 300; key L; wait 500; shot $T/lyrics2.png 3; page; key N; wait 700; page")
unset PICOAMP_FAKE_MEDIA
check "lyrics: another program's, the right version, synced" "$out" "lyrics state=synced lines=3 at=0 line='Fake one é'"
check "lyrics: instrumental" "$out" "lyrics state=instrumental"

# the MSX link (K): the stream (MP3 frames in time, the song in its ICY titles), the keys back, what
# plays, the cover (80 x 80 JPEG), the station list; another program's music, then a file's
sed -i "s|^msx_port = .*|msx_port = 18777|" $T/cfg/picoamp.ini
python3 tests/msx_client.py 18777 7 next prev toggle 'shuffle&on=1' > $T/msx.log 2>&1 &
CLI=$!
export PICOAMP_FAKE_MEDIA="Spotify|Fake Song|Fake Artist|Fake Album|200" PICOAMP_FAKE_ART=$PWD/$T/logo.jpg
out=$(run "msxlink on; follow; wait 9000; status")
unset PICOAMP_FAKE_MEDIA PICOAMP_FAKE_ART
wait $CLI
msx=$(cat $T/msx.log)
check "msx link: the stream" "$msx" "header content-type: audio/mpeg"
check "msx link: it says it is PicoAmp's" "$msx" "header x-picoamp: 1"
check "msx link: the song in its title" "$msx" "meta: StreamTitle='Fake Artist - Fake Song';"
check "msx link: N on the MSX: the next song here" "$msx" "meta: StreamTitle='Fake Artist - Fake Song 2';"
check "msx link: MP3 frames, one after the other" "$msx" "frames in a row: [1-9][0-9][0-9], kbps/rate: \[(160, 44100)\]"
check "msx link: pause on the MSX pauses it here" "$out" "state=2 .*title='Fake Song' .*system=1"
check "msx link: what plays" "$msx" "now: 200 {\"state\":\"paused\",\"title\":\"Fake Song\""
check "msx link: the cover, 80 x 80" "$msx" "cover size: 80x80"
check "msx link: the full screen's cover, fits 281 x 192" "$msx" "big cover: 200 [0-9]* bytes, 192x192"
check "msx link: shuffle on the MSX: shuffle here" "$msx" '"shuffle":true'
check "msx link: the station list" "$msx" "m3u: 200 #EXTM3U .*:18777/stream.mp3"
# PicoSing on the MSX: the song opened here (a YouTube video, a Spotify search), and USDB through this PC
python3 tests/usdb_fake.py 18790 > $T/usdb.log 2>&1 &
USDB=$!
export PICOAMP_USDB=http://127.0.0.1:18790/
python3 tests/sing_client.py 18777 > $T/sing.log 2>&1 &
CLI=$!
export PICOAMP_FAKE_MEDIA="Chrome|Never Gonna|Rick|Album|200"
out=$(run "msxlink on; wait 6000; status")
unset PICOAMP_FAKE_MEDIA PICOAMP_USDB
wait $CLI
kill $USDB 2>/dev/null || true
sing=$(cat $T/sing.log)
check "picosing: the video opens" "$out" "open url: https://www.youtube.com/watch?v=dQw4w9WgXcQ"
check "picosing: ... and is followed" "$sing" "/sing/open?yt=dQw4w9WgXcQ -> 200 b'ok"
check "picosing: not a video id" "$sing" "/sing/open?yt=bad -> 400"
check "picosing: a Spotify search, the web player without the app" "$out" "open url: https://open.spotify.com/search/ABBA%20Dancing%20Queen"
check "picosing: usdb, not logged in" "$sing" "interpret=nobody -> 200 b'<html>You are not logged in"
check "picosing: usdb, a wrong password" "$sing" "p=wrong -> 200 b'bad"
check "picosing: usdb, logged in (a cookie after a redirect)" "$sing" "p=s3cret%26x -> 200 b'ok"
check "picosing: usdb, the search as USDB's form" "$sing" "interpret=ABBA&title=&start=0&limit=20 -> 200 b'<table><tr class=\"list_tr1\" data-songid=\"7\"[^']*<td>ABBA</td>"
check "picosing: usdb, the song's text" "$sing" "/usdb/txt?id=7 -> 200 b'<textarea>#TITLE:Song Seven"
check "picosing: usdb, the cover" "$sing" "/usdb/cover?id=7 -> 200 b'.xff.xd8"
python3 tests/msx_client.py 18777 4 > $T/msx2.log 2>&1 &
CLI=$!
out=$(run "key Down; key Down; key Enter; wait 6000; msxlink off")
wait $CLI
check "msx link: a file's song" "$(cat $T/msx2.log)" "meta: StreamTitle='Unit Tester - Sine Café Song';"
grep -q "^msx_link = off" $T/cfg/picoamp.ini && echo "ok   msx link: off, kept" || { echo "FAIL msx link: not off"; fail=1; }
# its screen (the MSX as the PC's screen and remote: no sound): the song (in the MSX's characters), its
# time and state, the bars 25 times a second; seeking to a time and pause from the MSX
python3 tests/msx_client.py 18777 5.5 --screen 'seek&to=10' toggle 'vol&v=40' 'mute&on=1' > $T/msx3.log 2>&1 &
CLI=$!
out=$(run "msxlink on; key Down; key Down; key Enter; wait 7000; status; msxlink off")
wait $CLI
scr=$(cat $T/msx3.log)
check "msx screen: X-PicoAmp: 2" "$scr" "screen status: HTTP/1.0 200 OK | x-picoamp: 2"
check "msx screen: the song, in the MSX's characters" "$scr" "screen song: \['Unit Tester', 'Sine Caf.x82 Song', ''\]"
check "msx screen: its time and state" "$scr" "screen time: [0-9]* 30 p"
check "msx screen: the bars, 25 a second" "$scr" "screen bars: 1[0-9][0-9] lines in 6 s, [1-9][0-9]* with bars lit"
check "msx screen: the volume and mute from the MSX" "$out" "vol=40 .*muted=1"
check "msx screen: the volume, muted, shown there" "$scr" "screen time: [0-9]* 30 a 40 1"
check "msx screen: the words, synced, in rows of 40" "$scr" "screen words: s, 7 rows: 500 First line | 2000 Second line, a rather long one that does | 2000 not fit on one row of the page at all | 4000 Caf.x82 line, twice | 6000  | 8000 Last line | 12000 Caf.x82 line, twice"
check "msx screen: its cover made, then fetched" "$scr" "screen cover made: [0-9]* (fetched: [1-9][0-9]* bytes)"
check "msx screen: the format line" "$scr" "screen format: [0-9]*K 44.1KHZ ST"
check "msx screen: seeking to a time from the MSX" "$scr" "screen time: 1[01][0-9][0-9][0-9] 30"
check "msx screen: pause from the MSX" "$out" "state=2 .*title='Sine Café Song'"

# Sonos (tests/sonos_fake.py: three pretend speakers): the search, the rooms (a group with its
# coordinator's name, a bonded and a bridge left out), a room followed as a player: its song, time and
# cover, the keys to it (pause, next, volume, mute, seek, shuffle and repeat), a station's song
ffmpeg -loglevel error -y -f lavfi -i "testsrc=size=300x300:rate=1" -frames:v 1 -pix_fmt yuvj420p $T/sonos.jpg
python3 tests/sonos_fake.py 18900 18910 $T/sonos.jpg > $T/sonos.log 2>&1 &
SON=$!
sleep 0.7
export PICOAMP_SSDP=127.0.0.1:18900
sed -i "s|^folder = .*|folder = |; s|^view = .*|view = spectrum|" $T/cfg/picoamp.ini
out=$(run "wait 1800; list; key Home; key Down; key Down; key Enter; wait 2500; list")
check "sonos: the top list's entry" "$out" "^   1 Sonos"
check "sonos: the rooms" "$(printf '%s\n' "$out" | tail -3)" "9 Kitchen + 1"
check "sonos: one speaker" "$(printf '%s\n' "$out" | tail -1)" "9 Living Room"
out=$(run "wait 1500; key Home; key Down; key Down; key Enter; wait 2500; key End; key Enter; wait 2500; status; key V; key V; wait 400; page; key Space; wait 1300; status; key N; wait 1300; status; key -; key M; wait 1300; status; key .; key H; key R; wait 1300; status; key L; wait 1200; page; key Esc; key Home; key Down; key Enter; wait 2200; status; key N; key Space; wait 1300; status; key +; wait 1300; status")
check "sonos: a room's song, time and volume" "$out" "state=1 elapsed=[0-9]*/210 .*vol=30 title='Fake Song' artist='Fake Artist' album='Fake Album' .*system=1 source='Sonos Living Room'"
check "sonos: its cover" "$out" "^page 0 cover=ready"
check "sonos: Space pauses it" "$out" "state=2 .*title='Fake Song' "
check "sonos: N its next song" "$out" "state=2 .*title='Fake Song 2'"
check "sonos: volume and mute" "$out" "vol=25 .*title='Fake Song 2' .*muted=1"
check "sonos: shuffle and repeat" "$out" "source='Sonos Living Room' mode=3"
check "sonos: the lyrics" "$out" "^lyrics state="
check "sonos: a station's song (a group)" "$out" "state=1 elapsed=60/0 .*vol=40 title='Radio Song & Co' artist='Radio Artist' album='Radio Fake' .*source='Sonos Kitchen + 1'"
check "sonos: a station that cannot pause stops" "$out" "state=0 .*title='Radio Song & Co'"
check "sonos: the group's volume" "$out" "vol=45 .*source='Sonos Kitchen + 1'"
slog=$(curl -s http://127.0.0.1:18910/log)
check "sonos: told: pause, play" "$slog" "^Living Room Pause"
check "sonos: told: the next song" "$slog" "^Living Room Next"
check "sonos: told: the speaker's volume" "$slog" "^Living Room SetVolume <Channel>Master</Channel><DesiredVolume>25</DesiredVolume>"
check "sonos: told: mute" "$slog" "^Living Room SetMute <Channel>Master</Channel><DesiredMute>1</DesiredMute>"
check "sonos: told: seek" "$slog" "^Living Room Seek <Unit>REL_TIME</Unit><Target>0:00:1[0-9]</Target>"
check "sonos: told: shuffle and repeat" "$slog" "^Living Room SetPlayMode <NewPlayMode>SHUFFLE</NewPlayMode>"
check "sonos: a station: no next" "$(printf '%s\n' "$slog" | grep -c '^Kitchen Next')" "^0$"
check "sonos: told: the group's volume" "$slog" "^Kitchen SetGroupVolume <DesiredVolume>45</DesiredVolume>"
check "sonos: lyrics asked" "$(cat $T/web.log)" "lrclib get Fake Artist Fake Song"
# the Sonos bridge for PicoAmp for the web (on the MSX link's port), and the web app from this PC
mkdir -p $T/webapp && echo '<html>PicoAmp web</html>' > $T/webapp/index.html && printf '\0asm' > $T/webapp/picoamp.wasm
(cd $T/webapp && exec python3 -m http.server 18960 --bind 127.0.0.1) > /dev/null 2>&1 &
WEBAPP=$!
sleep 0.5
LP=18778
sed -i "s|^msx_port = .*|msx_port = $LP|" $T/cfg/picoamp.ini
mkdir -p "$T/Pics/Trip one" && cp msx_cover.jpg "$T/Pics/Trip one/Beach.jpg" && echo x > "$T/Pics/notes.txt" && cp msx_cover.jpg "$T/Pics/.hidden.jpg"
mkdir -p "$T/Songs/Album one" && head -c 300000 /dev/urandom > "$T/Songs/Album one/Song.mp3" && cp msx_cover.jpg "$T/Songs/Album one/cover.jpg" && echo x > "$T/Songs/Album one/notes.txt"
sed -i "s|^music = .*|music = $PWD/$T/Songs|" $T/cfg/picoamp.ini
mkdir -p "$T/Songs/Karaoke/ABBA - Waterloo" "$T/Songs/Karaoke/Duets/Two - Of Us" "$T/Songs/Karaoke/PICOSING"
printf '\357\273\277#TITLE:Waterloo\r\n#ARTIST:ABBA\r\n#MP3:Waterloo.mp3\r\n#BPM:300\r\n#GAP:100\r\n: 0 2 5 Wa\r\nE\r\n' > "$T/Songs/Karaoke/ABBA - Waterloo/ABBA - Waterloo.txt"
head -c 50000 /dev/urandom > "$T/Songs/Karaoke/ABBA - Waterloo/Waterloo.mp3"
printf '#TITLE:Of Us\n#ARTIST:Caf\303\251\tTwo\n#BPM:200\nP1\n: 0 1 1 a\nP2\n: 2 1 1 b\nE\n' > "$T/Songs/Karaoke/Duets/Two - Of Us/song.txt"
printf '#TITLE:Mine\n#BPM:100\n' > "$T/Songs/Karaoke/PICOSING/x.txt"
printf '#TITLE:Root\n#BPM:100\n' > "$T/Songs/Karaoke/root.txt"
if grep -q '^pictures = ' $T/cfg/picoamp.ini; then sed -i "s|^pictures = .*|pictures = $PWD/$T/Pics|" $T/cfg/picoamp.ini; else printf '[pictures]\npictures = %s\n' "$PWD/$T/Pics" >> $T/cfg/picoamp.ini; fi
PICOAMP_WEBAPP=http://127.0.0.1:18960/ PICOAMP_CONFIG=$T/cfg timeout 30 $BIN "msxlink on; wait 9000; msxlink off" > /dev/null 2>&1 &
APP=$!
sleep 2.5
br=$(curl -s "http://127.0.0.1:$LP/sonos/rooms"; echo; curl -s "http://127.0.0.1:$LP/sonos/now?id=RINCON_A"; curl -s "http://127.0.0.1:$LP/sonos/cmd?id=RINCON_A&c=pause";
     curl -s "http://127.0.0.1:$LP/sonos/vol?id=RINCON_B&v=12&m=1"; curl -s "http://127.0.0.1:$LP/sonos/now?id=RINCON_B"; echo "art $(curl -s "http://127.0.0.1:$LP/sonos/art?id=RINCON_A" | wc -c)";
     curl -si -X OPTIONS "http://127.0.0.1:$LP/sonos/rooms" | tr -d '\r'; curl -s "http://127.0.0.1:$LP/web/"; curl -si "http://127.0.0.1:$LP/web/picoamp.wasm" | tr -d '\r' | grep -a -i '^content-type' || true;
     echo "pics:"; curl -s "http://127.0.0.1:$LP/pics/list?path="; curl -s "http://127.0.0.1:$LP/pics/list?path=Trip%20one";
     echo "pic $(curl -s "http://127.0.0.1:$LP/pics/file?path=Trip%20one/Beach.jpg" | cmp - msx_cover.jpg >/dev/null && echo same)";
     echo "up $(curl -s -o /dev/null -w '%{http_code}' "http://127.0.0.1:$LP/pics/list?path=..")";
     echo "music:"; curl -s "http://127.0.0.1:$LP/music/list?path=Album%20one"; echo "song $(curl -s "http://127.0.0.1:$LP/music/file?path=Album%20one/Song.mp3" | cmp - "$T/Songs/Album one/Song.mp3" >/dev/null && echo same)";
     curl -si -H 'Range: bytes=1000-1999' "http://127.0.0.1:$LP/music/file?path=Album%20one/Song.mp3" | tr -d '\r' | grep -a -i '^HTTP\|^content-range\|^content-length';
     tail -c +1001 "$T/Songs/Album one/Song.mp3" | head -c 1000 > $T/part.bin;
     echo "part $(curl -s -H 'Range: bytes=1000-1999' "http://127.0.0.1:$LP/music/file?path=Album%20one/Song.mp3" | cmp - $T/part.bin >/dev/null && echo same)";
     echo "end $(curl -s -H 'Range: bytes=-128' "http://127.0.0.1:$LP/music/file?path=Album%20one/Song.mp3" | wc -c)";
     echo "mup $(curl -s -o /dev/null -w '%{http_code}' "http://127.0.0.1:$LP/music/file?path=../x.mp3")";
     echo "sing:"; curl -s "http://127.0.0.1:$LP/sing/songs?path=Karaoke" | tr '\t' '|'; echo "slist:"; curl -s "http://127.0.0.1:$LP/sing/list?path=Karaoke";
     echo "stxt $(curl -s "http://127.0.0.1:$LP/sing/file?path=Karaoke/ABBA%20-%20Waterloo/ABBA%20-%20Waterloo.txt" | cmp - "$T/Songs/Karaoke/ABBA - Waterloo/ABBA - Waterloo.txt" >/dev/null && echo same)";
     curl -si -H 'Range: bytes=100-199' "http://127.0.0.1:$LP/sing/file?path=Karaoke/ABBA%20-%20Waterloo/Waterloo.mp3" | tr -d '\r' | grep -a -i '^HTTP\|^content-range' | sed 's/^/s/';
     echo "sup $(curl -s -o /dev/null -w '%{http_code}' "http://127.0.0.1:$LP/sing/list?path=Karaoke/..")";
     echo "sopen $(curl -s "http://127.0.0.1:$LP/sing/open?file=Karaoke/ABBA%20-%20Waterloo/Waterloo.mp3")";
     echo "snone $(curl -s -o /dev/null -w '%{http_code}' "http://127.0.0.1:$LP/sing/open?file=Karaoke/none.mp3")";
     echo "stxtopen $(curl -s -o /dev/null -w '%{http_code}' "http://127.0.0.1:$LP/sing/open?file=Karaoke/root.txt")")
wait $APP || true
kill $WEBAPP 2>/dev/null || true
check "picosing folders: the songs, 4 deep, with artist, title and duet (not the root's .txt nor PICOSING's)" "$(echo "$br" | sed -n '/^sing:/,/^slist:/p' | sort | tr '\n' '~')" '^Karaoke/ABBA - Waterloo/ABBA - Waterloo.txt|ABBA|Waterloo|0~Karaoke/Duets/Two - Of Us/song.txt|Café Two|Of Us|1~sing:~slist:~$'
check "picosing folders: a folder's list" "$br" "^d ABBA - Waterloo"
check "picosing folders: a .txt" "$br" "^stxt same"
check "picosing folders: Range" "$br" "^sContent-Range: bytes 100-199/50000"
check "picosing folders: nothing above" "$br" "^sup 403"
check "picosing folders: this player plays the song" "$br" "^sopen ok"
check "picosing folders: no such song" "$br" "^snone 404"
check "picosing folders: only music is played" "$br" "^stxtopen 404"
check "sonos bridge: the rooms" "$br" '"rooms":\[{"id":"RINCON_B","name":"Kitchen + 1","members":2},{"id":"RINCON_A","name":"Living Room","members":1}\]'
check "sonos bridge: a room now" "$br" '"app":"Sonos Living Room","title":"Fake Song 2","artist":"Fake Artist"'
check "sonos bridge: a key" "$(curl -s http://127.0.0.1:18910/log | tail -3)" "^Living Room Pause"
check "sonos bridge: the group's volume and mute" "$br" '"title":"Radio Song & Co".*"volume":12,"muted":true'
check "sonos bridge: the cover" "$br" "^art [1-9][0-9]*"
check "sonos bridge: a page of another site may ask" "$br" "^Access-Control-Allow-Private-Network: true"
check "the web app from this PC" "$br" "^<html>PicoAmp web</html>"
check "the web app: wasm as wasm" "$br" "^Content-Type: application/wasm"
check "pictures bridge: the folder (folders, pictures; no others)" "$(printf '%s\n' "$br" | sed -n '/^pics:/,/^pic /p' | tr '\n' '|')" "^pics:\|d Trip one\|d Trip one\|f Beach.jpg\|pic |^pics:\|d Trip one\|f Beach.jpg\|pic "
check "pictures bridge: a picture" "$br" "^pic same"
check "pictures bridge: nothing above the folder" "$br" "^up 403"
check "music bridge: the folder (music and its cover; no others)" "$(printf '%s\n' "$br" | sed -n '/^music:/,/^song /p' | tr '\n' '|')" "^music:\|f Song.mp3\|f cover.jpg\|song |^music:\|f cover.jpg\|f Song.mp3\|song "
check "music bridge: a song whole" "$br" "^song same"
check "music bridge: a part (Range: 206)" "$(printf '%s\n' "$br" | grep -i '^HTTP/1.0 206\|^content-range: bytes 1000-1999/300000\|^content-length: 1000' | wc -l)" "^3$"
check "music bridge: the part's bytes" "$br" "^part same"
check "music bridge: the last bytes (bytes=-128)" "$br" "^end 128"
check "music bridge: nothing above the folder" "$br" "^mup 403"
kill $SON 2>/dev/null || true
unset PICOAMP_SSDP

# PicoTube on the MSX: the PC's screen or a window (the test build's moving test picture;
# its player window has still parts around a 16:9 video)
sed -i "s|^msx_port = .*|msx_port = 18778|" $T/cfg/picoamp.ini
( python3 tests/video_client.py 18778 3 "w42&crop=0" $T/video_w42.png > $T/video.log 2>&1
  python3 tests/video_client.py 18778 7 "w42" > $T/video_crop.log 2>&1
  python3 tests/video_client.py 18778 2 "screen&mode=s8" > $T/video_s8.log 2>&1
  python3 tests/video_client.py 18778 2 "screen&mode=s5l&bri=2" > $T/video_s5l.log 2>&1
  python3 tests/video_client.py 18778 3 "screen&mode=s8&still=0" > $T/video_still0.log 2>&1
  python3 tests/video_client.py 18778 3 "screen&mode=s8&still=3" > $T/video_still3.log 2>&1 ) &
CLI=$!
out=$(run "msxlink on; wait 30000; msxlink off")
wait $CLI || true
vid=$(cat $T/video.log)
check "picotube: the list of screens and windows" "$vid" "^sources: 200 screen	The whole screen 1280x720 | w42	Test player"
check "picotube: the stream starts" "$vid" "^magic: b'PTV1'"
check "picotube: the whole 4:3 window fits 128 x 96" "$vid" "^size: 128x96"
check "picotube: about 25 pictures a second (24-26)" "$(printf '%s\n' "$vid" | sed -n 's/^pictures: .* = \([0-9]*\)\..*/\1/p')" "^2[456]$"
check "picotube: the lines under the picture" "$vid" "^info: PicoAmp / STOP"
check "picotube: the PC's time with each picture" "$vid" "^pc times: [0-9][0-9]*, how: T$"
check "picotube: the volume a step down" "$vid" "^vol d=-5: 200 b'ok"
check "picotube: the part that moves (the 16:9 video in the window)" "$(cat $T/video_crop.log)" "^size: 128x7[02]$"
check "picotube: SCREEN 8" "$(cat $T/video_s8.log)" "^size: 128x72 SCREEN 8$"
check "picotube: SCREEN 5 large (192 x 144 box)" "$(cat $T/video_s5l.log)" "^size: 192x108$"
b0=$(sed -n 's/^bytes: .*, \([0-9]*\) a picture$/\1/p' $T/video_still0.log)
b3=$(sed -n 's/^bytes: .*, \([0-9]*\) a picture$/\1/p' $T/video_still3.log)
check "picotube: still=3 sends fewer bytes than still=0 ($b3 < $b0)" "$([ -n "$b0" ] && [ -n "$b3" ] && [ "$b3" -lt "$b0" ] && echo yes)" "^yes$"

# PicoTube's movies (the movie window, Y): a video file and a link (yt-dlp: tests/fake_tools)
# to NAME.PTV + NAME.MP3, then the outbox the cartridge fetches them from
ffmpeg -loglevel error -y -f lavfi -i "testsrc=size=320x180:rate=25:duration=6" -f lavfi -i "sine=f=440:d=6" \
    -c:v libx264 -pix_fmt yuv420p -c:a aac -shortest "$T/Mövie test.mp4"
export PICOAMP_MOVIES=$PWD/$T/movies PICOAMP_TOOLS=$PWD/tests/fake_tools FAKE_YTDLP_VIDEO=$PWD/$T/Mövie\ test.mp4
( set +e
  for i in $(seq 1 120); do curl -s -o /dev/null "http://localhost:18778/movies/outbox" && break; sleep 0.5; done
  for u in "list?path=" ; do printf 'list ' ; curl -s "http://localhost:18778/movies/$u" | tr '\n' '|'; echo; done
  printf 'file '; curl -s -o $T/mv_part -w '%{http_code} %{size_download}' -H 'Range: bytes=-7' "http://localhost:18778/movies/file?path=Movie%20test.PTV"; echo " $(od -An -c -N1 $T/mv_part | tr -d ' ')"
  printf 'up '; curl -s -o /dev/null -w '%{http_code}\n' "http://localhost:18778/movies/file?path=..%2Fpicoamp.ini"
  for u in outbox "get?f=Movie+test.PTV&o=0" "get?f=Movie%20test.MP3&o=100" "done?f=Movie+test.MP3" outbox "get?f=..%2Fpicoamp.ini&o=0"; do
    printf '%s ' "$u"; curl -s -o $T/mv_got -w '%{http_code} %{size_download}\n' "http://localhost:18778/movies/$u"
    [ "$u" = outbox ] && tr '\t\n' '=|' < $T/mv_got && echo
    [ "${u#get?f=Movie+test.PTV}" != "$u" ] && cmp -s $T/mv_got "$T/movies/Movie test.PTV" && echo "ptv same"
  done ) > $T/movies.log 2>&1 &
CLI=$!
out=$(run "movietools; moviemp3 on; movie $PWD/$T/Mövie test.mp4; moviewait; moviesend; moviemp3 off; movie https://www.youtube.com/watch?v=t3st; moviewait; movie https://youtu.be/bad; moviewait; movie /no/such.mp4; moviewait; msxlink on; wait 9000; msxlink off")
wait $CLI || true
mv=$(cat $T/movies.log)
check "movies: ffmpeg, ffprobe, yt-dlp found" "$out" "^tools ffmpeg=1 ffprobe=1 python=[01] ytdlp=1"
check "movies: a file converted (name without accents)" "$out" "^movie phase=4 name='Movie test' .*pictures=150 length=6000"
check "movies: a link converted (its title; no separate MP3 asked)" "$out" "^movie phase=4 name='Unicode Test Video t3st' .* mp3='' "
check "movies: the sound inside the movie, the index at its end" "$(python3 tests/ptv_check.py "$T/movies/Movie test.PTV")" "^version 2 sound 1 pictures 150 audio [0-9]* keys 2 index ok$"
check "movies: the movie folder for PicoTube (a folder's movies, their length, how made)" "$mv" "^list f [0-9]* 6000 Movie test.PTV|i 8 128 106 96 64 [0-9][0-9]*|t [0-9]\{8\}|f [0-9]* 6000 Unicode Test Video t3st.PTV|i 8 128 106 96 64 [0-9][0-9]*|t [0-9]\{8\}|$"
check "movies: a movie's last bytes (Range: its index's place)" "$mv" "^file 206 7 Z$"
check "movies: nothing above the movie folder" "$mv" "^up 403$"
check "movies: a link's movie says where it came from ('U')" "$(python3 tests/ptv_check.py --src "$T/movies/Unicode Test Video t3st.PTV")" "src https://www.youtube.com/watch?v=t3st"
check "movies: a file's movie does not" "$(python3 tests/ptv_check.py --src "$T/movies/Movie test.PTV")" "^src -$"
check "movies: a link yt-dlp cannot fetch" "$out" "^movie phase=5 .*msg='yt-dlp: ERROR: \[youtube\] bad: Video unavailable'"
# black borders: a 4:3 film in a 16:9 video (with a black stretch, which must not count)
ffmpeg -v error -y -f lavfi -i "testsrc2=size=320x240:rate=25" -t 12 -vf "drawbox=enable='between(t,4,6)':x=0:y=0:w=iw:h=ih:color=black:t=fill,pad=640:360:(ow-iw)/2:(oh-ih)/2:black" -c:v libx264 -preset ultrafast "$T/Pillar.mp4" 2>/dev/null
bo=$(run "movie $PWD/$T/Pillar.mp4; moviewait; movieborders keep; movie $PWD/$T/Pillar.mp4; moviewait; movieborders cut")
check "movies: black borders cut (a 4:3 film in 16:9)" "$bo" "^movie phase=4 .*black borders cut: 320x240 of 640x360'"
check "movies: black borders kept when asked" "$bo" "^movie phase=4 name='Pillar' .*no sound)'$"
check "movies: not a video" "$out" "^movie phase=5 .*msg='ffprobe cannot read it"
check "movies: the fetched video is not kept" "$(ls $T/movies/download 2>&1 | wc -l)" "^0$"
check "movies: the outbox (the sound first)" "$mv" "^[0-9]*=Movie test.MP3|[0-9]*=Movie test.PTV|$"
check "movies: a file whole" "$mv" "^ptv same"
check "movies: a file from an offset" "$mv" "^get?f=Movie%20test.MP3&o=100 200 "
check "movies: the card has it: it leaves the outbox" "$(printf '%s\n' "$mv" | grep '=Movie' | tail -1)" "^[0-9]*=Movie test.PTV|$"
check "movies: only what is in the outbox" "$mv" "^get?f=..%2Fpicoamp.ini&o=0 404"

# YouTube for PicoTube (the cartridge asks): a search, the clipboard's link, a movie
# made at 96 kbit/s and played while it is made (/movies/yt/file grows), the status
rm -f "$T/movies/Unicode Test Video s01.PTV"
( set +e
  for i in $(seq 1 120); do curl -s -o /dev/null "http://localhost:18778/movies/yt/status" && break; sleep 0.5; done
  printf 'search '; curl -s "http://localhost:18778/movies/yt/search?q=cats+and+dogs" | grep -v '^$' | tr '\n' '|'; echo
  printf 'slow '; curl -s "http://localhost:18778/movies/yt/search?q=slow" | tr '\n' '|'; echo
  printf 'clip '; curl -s "http://localhost:18778/movies/yt/search?q=" | grep -v '^$' | tr '\n' '|'; echo
  printf 'fail '; curl -s "http://localhost:18778/movies/yt/search?q=bad" | grep -v '^$' | tr '\n' '|'; echo
  printf 'get '; curl -s "http://localhost:18778/movies/yt/get?id=s01"
  printf 'other '; curl -s "http://localhost:18778/movies/yt/get?id=s02"
  for i in $(seq 1 100); do st=$(curl -s "http://localhost:18778/movies/yt/status"); [ "${st#* * 1 }" != "$st" ] && break; sleep 0.1; done
  printf 'ready %s\n' "$(echo "$st" | head -1)"
  printf 'tail '; curl -s -o /dev/null -w '%{http_code}\n' -H 'Range: bytes=-7' "http://localhost:18778/movies/yt/file?id=s01"
  curl -s -o $T/yt_grown "http://localhost:18778/movies/yt/file?id=s01"
  printf 'status '; curl -s "http://localhost:18778/movies/yt/status" | tr '\n' '|'; echo
  # (the same; only the note's average KB/s, bytes 53-54, is written at the end: it may differ)
  [ "$(stat -c %s $T/yt_grown)" = "$(stat -c %s "$T/movies/Unicode Test Video s01.PTV")" ] && \
    [ "$(cmp -l $T/yt_grown "$T/movies/Unicode Test Video s01.PTV" | awk '$1 != 53 && $1 != 54' | wc -l)" = 0 ] && echo "grown same"
  curl -s -o $T/yt_from -H 'Range: bytes=1000-' "http://localhost:18778/movies/yt/file?id=s01"
  tail -c +1001 "$T/movies/Unicode Test Video s01.PTV" | cmp -s - $T/yt_from && echo "from 1000 same"
  printf 'wrong '; curl -s -o /dev/null -w '%{http_code}\n' "http://localhost:18778/movies/yt/file?id=s09"
  printf 'page2 '; curl -s "http://localhost:18778/movies/yt/search?q=cats&p=2" | grep -v '^$' | head -2 | tr '\n' '|'; echo
  printf 'count1 '; curl -s "http://localhost:18778/movies/yt/search?q=cats" | grep -c '^y '
  printf 'opts '; curl -s "http://localhost:18778/movies/yt/get?id=s07&m=s5&k=64&r=48&b=1"
  for i in $(seq 1 100); do st=$(curl -s "http://localhost:18778/movies/yt/status"); [ "${st#done}" != "$st" ] && break; sleep 0.1; done
  printf 'optsdone %s\n' "$(echo "$st" | head -1)"
  cp "$T/movies/Unicode Test Video s07.PTV" $T/yt_opts.ptv
  printf 'del '; curl -s "http://localhost:18778/movies/delete?path=Unicode%20Test%20Video%20s07.PTV"
  printf 'delgone '; [ -e "$T/movies/Unicode Test Video s07.PTV" ] && echo there || echo gone
  printf 'delbad '; curl -s -o /dev/null -w '%{http_code}\n' "http://localhost:18778/movies/delete?path=..%2Fpicoamp.ini"
  printf 'speed0 '; curl -s "http://localhost:18778/speed?kb=0"
  printf 'speed '; curl -s "http://localhost:18778/speed?kb=300" | wc -c
) > $T/yt.log 2>&1 &
CLI=$!
export FAKE_YTDLP_SLOW_WORDS=slow FAKE_CLIPBOARD="https://www.youtube.com/watch?v=c1ip"
out=$(run "msxlink on; wait 25000; msxlink off")
wait $CLI || true
yt=$(cat $T/yt.log)
check "youtube: a search (titles for the MSX, lengths in ms)" "$yt" "^search y s01 62500 Sok cats and dogs nummer 1|y s02 63500 Sok cats and dogs nummer 2|y s03 64500 "
check "youtube: a slow search keeps the line alive (empty lines)" "$yt" "^slow ||y s01"
check "youtube: nothing typed: the link on the PC's clipboard" "$yt" "^clip y c1ip 0 The linked video|$"
check "youtube: a search yt-dlp cannot do" "$yt" "^fail e ERROR YOUTUBE BAD VIDEO UNAVAILABLE|$"
check "youtube: making one" "$yt" "^get ok$"
check "youtube: one at a time" "$yt" "^other e THE PC IS MAKING ANOTHER MOVIE$"
check "youtube: ready to play while it is made" "$yt" "^ready [a-z]* [0-9-]* 1 6000$"
check "youtube: no tail before it is made (no index yet)" "$yt" "^tail 416$"
check "youtube: the growing file is the movie" "$yt" "^grown same$"
check "youtube: from a byte on" "$yt" "^from 1000 same$"
check "youtube: only the one being made" "$yt" "^wrong 404$"
check "youtube: the second page (16-30)" "$yt" "^page2 y s16 77500 Sok cats nummer 16|y s17 "
check "youtube: 15 a page" "$yt" "^count1 15$"
check "youtube: PicoTube's choices" "$yt" "^opts ok$"
check "youtube: made with them" "$yt" "^optsdone done 100 1 6000$"
check "delete: PicoTube's D (the recycle bin; here deleted)" "$yt" "^del ok$"
check "delete: it is gone" "$yt" "^delgone gone$"
check "delete: only movies in the movie folder" "$yt" "^delbad 403$"
check "speed test: an answer" "$yt" "^speed0 ok$"
check "speed test: 300 KB" "$yt" "^speed 307200$"

# PicoTube's previews (p=1): made in History, only the last 5 kept; G keeps one (by its
# id while it plays or is made, or by its path in History): into the movie folder
( set +e
  for i in $(seq 1 120); do curl -s -o /dev/null "http://localhost:18778/movies/yt/status" && break; sleep 0.5; done
  for n in 1 2 3 4 5 6; do
    curl -s "http://localhost:18778/movies/yt/get?id=p0$n&p=1&r=0&k=128" >> $T/prev_get.log
    for i in $(seq 1 100); do st=$(curl -s "http://localhost:18778/movies/yt/status"); [ "${st#done}" != "$st" ] && break; sleep 0.1; done
    sleep 1.1
  done
  printf 'hist '; ls "$T/movies/History" | grep -c PTV
  printf 'oldest '; [ -e "$T/movies/History/Unicode Test Video p01.PTV" ] && echo there || echo gone
  printf 'notroot '; [ -e "$T/movies/Unicode Test Video p06.PTV" ] && echo there || echo no
  printf 'list '; curl -s "http://localhost:18778/movies/list?path=History" | grep -c '^f '
  printf 'nodl '; curl -s "http://localhost:18778/movies/list?path=" | grep -c '^d download' 
  printf 'page '; curl -s "http://localhost:18778/movies/list?path=History&from=0&n=2&sort=d" | grep -E '^(f|t|\+) ' | cut -c1 | tr -d '\n'; echo
  printf 'page3 '; curl -s "http://localhost:18778/movies/list?path=History&from=4&n=2&sort=s" | grep -E '^(f|t|\+) ' | cut -c1 | tr -d '\n'; echo
  printf 'day '; curl -s "http://localhost:18778/movies/list?path=History&sort=l" | grep -m1 '^t ' | grep -c "^t $(date +%Y%m%d)$"
  printf 'keepid '; curl -s "http://localhost:18778/movies/yt/keep?id=p06"
  printf 'keptid '; [ -e "$T/movies/Unicode Test Video p06.PTV" ] && [ ! -e "$T/movies/History/Unicode Test Video p06.PTV" ] && echo moved || echo no
  printf 'stillplays '; curl -s -o $T/kept_stream "http://localhost:18778/movies/yt/file?id=p06"; cmp -s $T/kept_stream "$T/movies/Unicode Test Video p06.PTV" && echo same || echo differs
  printf 'keeppath '; curl -s "http://localhost:18778/movies/keep?path=History%2FUnicode%20Test%20Video%20p03.PTV"
  printf 'keeptwice '; curl -s "http://localhost:18778/movies/keep?path=History%2FUnicode%20Test%20Video%20p03.PTV"
  printf 'keepnot '; curl -s "http://localhost:18778/movies/keep?path=Movie%20test.PTV"
  printf 'keepgone '; curl -s "http://localhost:18778/movies/yt/keep?id=zz9"
  printf 'replay '; curl -s "http://localhost:18778/movies/yt/get?id=p04&p=1" | tr '\n' '|'; curl -s "http://localhost:18778/movies/yt/status" | head -1 | tr '\n' '|'
  curl -s -o $T/replay "http://localhost:18778/movies/yt/file?id=p04"; cmp -s $T/replay "$T/movies/History/Unicode Test Video p04.PTV" && echo same || echo differs
  printf 'replaykept '; curl -s "http://localhost:18778/movies/yt/get?id=p06&p=1" | tr '\n' '|'
  curl -s -o $T/replay2 "http://localhost:18778/movies/yt/file?id=p06"; cmp -s $T/replay2 "$T/movies/Unicode Test Video p06.PTV" && echo same || echo differs
  printf 'anew '; curl -s "http://localhost:18778/movies/yt/get?id=p04&p=1&new=1" | tr '\n' '|'
  for i in $(seq 1 100); do st=$(curl -s "http://localhost:18778/movies/yt/status"); [ "${st#done}" != "$st" ] && break; sleep 0.1; done
  grep -c "made anew (E): deleted .*p04" "$T/movies/History/keep.log"
  printf 'anewthere '; [ -e "$T/movies/History/Unicode Test Video p04.PTV" ] && echo there || echo gone
  sleep 2
  printf 'keepother '; curl -s "http://localhost:18778/movies/yt/keep?id=p02"
  curl -s -o /dev/null "http://localhost:18778/movies/yt/get?id=p07&p=1"
  printf 'keeplater '; curl -s "http://localhost:18778/movies/yt/keep?id=p07"
  for i in $(seq 1 100); do st=$(curl -s "http://localhost:18778/movies/yt/status"); [ "${st#done}" != "$st" ] && break; sleep 0.1; done
  curl -s -o /dev/null "http://localhost:18778/movies/yt/status"
  printf 'keptlater '; [ -e "$T/movies/Unicode Test Video p07.PTV" ] && echo moved || echo no
  curl -s -o /dev/null "http://localhost:18778/movies/yt/get?id=p09&p=1"
  printf 'keepquiet '; curl -s "http://localhost:18778/movies/yt/keep?id=p09"
  sleep 10
  printf 'keptquiet '; [ -e "$T/movies/Unicode Test Video p09.PTV" ] && echo moved || echo no
  curl -s -o /dev/null "http://localhost:18778/movies/yt/get?id=p10&p=1"
  for i in $(seq 1 100); do st=$(curl -s "http://localhost:18778/movies/yt/status"); [ "${st#done}" != "$st" ] && break; sleep 0.1; done
  curl -s --limit-rate 40k -o $T/slow "http://localhost:18778/movies/yt/file?id=p10" & SLOW=$!
  sleep 1
  printf 'keepread '; curl -s "http://localhost:18778/movies/yt/keep?id=p10"
  printf 'whileread '; [ -e "$T/movies/History/Unicode Test Video p10.PTV" ] && echo stays || echo moved
  wait $SLOW; sleep 3
  printf 'afterread '; [ -e "$T/movies/Unicode Test Video p10.PTV" ] && [ ! -e "$T/movies/History/Unicode Test Video p10.PTV" ] && echo moved || echo no
  printf 'readall '; cmp -s $T/slow "$T/movies/Unicode Test Video p10.PTV" && echo same || echo differs
  printf 'thumbs '; curl -s "http://localhost:18778/movies/yt/thumbs?w=80&h=45&ids=abc,def-1,bad%21" -o $T/thumbs; wc -c < $T/thumbs
  printf 'thumbpx '; od -An -tu1 -j 0 -N 1 $T/thumbs | tr -d ' '; od -An -tu1 -j 3599 -N 1 $T/thumbs | tr -d ' '
  printf 'thumbbad '; curl -s -o /dev/null -w '%{http_code}\n' "http://localhost:18778/movies/yt/thumbs?w=80&h=45&ids="
  printf 'again '; curl -s "http://localhost:18778/movies/yt/get?id=p08"
  for i in $(seq 1 100); do st=$(curl -s "http://localhost:18778/movies/yt/status"); [ "${st#done}" != "$st" ] && break; sleep 0.1; done
  printf 'normal '; [ -e "$T/movies/Unicode Test Video p08.PTV" ] && echo root || echo no
) > $T/prev.log 2>&1 &
CLI=$!
export PICOAMP_TEST_THUMB=$PWD/tests/thumb.jpg
out=$(run "msxlink on; wait 58000; msxlink off")
unset PICOAMP_TEST_THUMB
wait $CLI || true
pv=$(cat $T/prev.log)
check "previews: only the last 5 in History" "$pv" "^hist 5$"
check "previews: the oldest went" "$pv" "^oldest gone$"
check "previews: not in the movie folder" "$pv" "^notroot no$"
check "previews: History for PicoTube's list" "$pv" "^list 5$"
check "previews: the download folder is never listed" "$pv" "^nodl 0$"
check "previews: E makes one anew (the old preview deleted)" "$pv" "^anew ok p|1$"
check "previews: the new one in History" "$pv" "^anewthere there$"
check "movie list: a page in an order, then + NEXT" "$pv" "^page ftft+$"
check "movie list: the last page, no more" "$pv" "^page3 ft$"
check "movie list: the day each came (t YYYYMMDD)" "$pv" "^day 1$"
check "previews: G by its id" "$pv" "^keepid ok Unicode Test Video p06.PTV$"
check "previews: kept = moved into the movie folder" "$pv" "^keptid moved$"
check "previews: it still plays after it moved" "$pv" "^stillplays same$"
check "previews: G on one in History" "$pv" "^keeppath ok Unicode Test Video p03.PTV$"
check "previews: once" "$pv" "^keeptwice e ONLY ONE OF THE HISTORY$"
check "previews: only History's" "$pv" "^keepnot e ONLY ONE OF THE HISTORY$"
check "previews: by id one of the earlier previews too" "$pv" "^keepother ok Unicode Test Video p02.PTV$"
check "previews: by id one that is gone" "$pv" "^keepgone e NOT ON THE PC ANY MORE: PLAY IT, THEN G$"
check "previews: played again from History at once (not made again)" "$pv" "^replay ok p|done 100 1 6000|same$"
check "previews: a kept one plays again from the movie folder" "$pv" "^replaykept ok p|same$"
check "previews: G while it is made: kept when made" "$pv" "^keeplater \(later\|ok .*\)$"
check "previews: ... and it is" "$pv" "^keptlater moved$"
check "previews: G while made, then nothing more asked" "$pv" "^keepquiet later$"
check "previews: ... kept anyway once made" "$pv" "^keptquiet moved$"
check "previews: G while it is read: later" "$pv" "^keepread later$"
check "previews: ... not moved while read" "$pv" "^whileread stays$"
check "previews: ... moved when the stream ended" "$pv" "^afterread moved$"
check "previews: ... the stream was whole" "$pv" "^readall same$"
check "previews: without p=1 as before" "$pv" "^again ok$"
check "previews: the answer says preview" "$(grep -c "^ok p$" $T/prev_get.log 2>/dev/null)" "^[1-9]"
check "previews: ... into the movie folder" "$pv" "^normal root$"
check "covers: two asked (a bad id left out), 80 x 45 each" "$pv" "^thumbs 7200$"
check "covers: SCREEN 8 colours (dark at the top left, red at the bottom right)" "$pv" "^thumbpx [0-9]*$"
check "covers: nothing asked: 400" "$pv" "^thumbbad 400$"

# PicoTube's playlists: the movie folder's Playlists (.m3u/.m3u8), each line for PicoTube
mkdir -p "$T/movies/Playlists" "$T/movies/Cats"
cp "$T/movies/Unicode Test Video p08.PTV" "$T/movies/Cats/Kitten.PTV"
printf '\357\273\277#EXTM3U\r\n#EXTINF:61,Caf\303\251 song\r\nhttps://www.youtube.com/watch?v=abcdefghijk&t=3\r\n..\\Cats\\Kitten.PTV\r\nfile:///%s/Cats/Kitten.PTV\r\nC:\\Elsewhere\\x.mp4\r\nhttps://youtu.be/ABCDEFGHIJK\r\npc:Cats/Kitten.PTV\r\nhttp://nas.local/movie.ptv\r\n../../outside.PTV\r\n' "$(echo "$PWD/$T/movies" | sed 's| |%20|g')" > "$T/movies/Playlists/Party mix.m3u"
printf '#EXTM3U\n' > "$T/movies/Playlists/Empty.M3U8"
printf 'not a list\n' > "$T/movies/Playlists/notes.txt"
( set +e
  for i in $(seq 1 120); do curl -s -o /dev/null "http://localhost:18778/movies/yt/status" && break; sleep 0.5; done
  printf 'lists '; curl -s "http://localhost:18778/movies/playlists" | tr '\n' '|'; echo
  curl -s "http://localhost:18778/movies/playlist?name=Party%20mix" | sed 's/^/pl /' | tr '\t' '~'
  printf 'nolist '; curl -s -o /dev/null -w '%{http_code}\n' "http://localhost:18778/movies/playlist?name=Nope"
  printf 'empty '; curl -s "http://localhost:18778/movies/playlist?name=Empty" | tr '\n' '|'; echo
) > $T/pl.log 2>&1 &
CLI=$!
out=$(run "msxlink on; wait 6000; msxlink off")
wait $CLI || true
pl=$(cat $T/pl.log)
echo "$pl" | sed 's/^/    pl: /' | head -20
check "playlists: the .m3u and .m3u8 (not other files)" "$pl" "^lists l Empty|l Party mix|$"
check "playlists: YouTube's watch link, its title for the MSX" "$pl" "^pl t~y~61000~abcdefghijk~Caf. song$"
check "playlists: a movie beside it (..\\)" "$pl" "^pl t~p~[0-9]*~Cats/Kitten.PTV~Kitten$"
check "playlists: a file:/// address" "$pl" "^pl t~p~[0-9]*~Cats/Kitten.PTV~Kitten$"
check "playlists: youtu.be" "$pl" "^pl t~y~0~ABCDEFGHIJK~ABCDEFGHIJK$"
check "playlists: PicoTube's own pc:" "$pl" "^pl t~p~0~Cats/Kitten.PTV~Cats/Kitten.PTV$"
check "playlists: a server's address" "$pl" "^pl t~u~0~http://nas.local/movie.ptv~"
check "playlists: not for PicoTube: skipped (an .mp4 elsewhere, outside the folder)" "$pl" "^pl s 2$"
check "playlists: no such one: 404" "$pl" "^nolist 404$"
check "playlists: an empty one" "$pl" "^empty s 0|$"

# YouTube's bot check ("Sign in to confirm you're not a bot"): the message, then the sign-in
# (youtube_cookies = firefox: --cookies-from-browser firefox; a cookies.txt: --cookies)
T2=$T/botcheck
mkdir -p $T2/cfg $T2/movies
printf 'msx_port = 18779\r\n' > $T2/cfg/picoamp.ini
out=$(PICOAMP_CONFIG=$T2/cfg PICOAMP_MUSIC=$PWD/$T/Music PICOAMP_MOVIES=$PWD/$T2/movies FAKE_YTDLP_LOG=$PWD/$T2/ytlog timeout 60 $BIN "movietools; movie https://www.youtube.com/watch?v=botcheck; moviewait" 2>&1)
check "youtube sign-in: none yet: the message says where" "$out" "YouTube asks for a sign-in: PicoAmp's movie window, YouTube sign-in"
printf 'msx_port = 18779\r\nyoutube_cookies = firefox\r\n' > $T2/cfg/picoamp.ini
out=$(PICOAMP_CONFIG=$T2/cfg PICOAMP_MUSIC=$PWD/$T/Music PICOAMP_MOVIES=$PWD/$T2/movies FAKE_YTDLP_LOG=$PWD/$T2/ytlog timeout 60 $BIN "movietools; movie https://www.youtube.com/watch?v=botcheck; moviewait" 2>&1)
check "youtube sign-in: Firefox's cookies: it is fetched" "$out" "^movie phase=4 "
check "youtube sign-in: yt-dlp is given Firefox's cookies" "$(cat $T2/ytlog)" "--cookies-from-browser firefox"
printf 'msx_port = 18779\r\nyoutube_cookies = %s\r\n' "$PWD/$T2/cookies.txt" > $T2/cfg/picoamp.ini
: > $T2/ytlog
out=$(PICOAMP_CONFIG=$T2/cfg PICOAMP_MUSIC=$PWD/$T/Music PICOAMP_MOVIES=$PWD/$T2/movies FAKE_YTDLP_LOG=$PWD/$T2/ytlog timeout 60 $BIN "movietools; movie https://www.youtube.com/watch?v=botcheck; moviewait" 2>&1)
check "youtube sign-in: a cookies.txt: --cookies" "$(cat $T2/ytlog)" "--cookies $PWD/$T2/cookies.txt"
grep -q "youtube_cookies = $PWD/$T2/cookies.txt" $T2/cfg/picoamp.ini && echo "kept" > $T2/kept
check "youtube sign-in: kept in picoamp.ini" "$(cat $T2/kept 2>/dev/null)" "^kept$"

# YouTube's JavaScript challenge (yt-dlp 2025.11 on): without Deno the message says so; with
# Deno (or Node 20+) yt-dlp is told which (--js-runtimes deno:PATH)
mkdir -p $T2/nojs $T2/withjs
cp tests/fake_tools/yt-dlp $T2/nojs/ && cp tests/fake_tools/yt-dlp $T2/withjs/
ln -sf "$(command -v ffmpeg)" $T2/nojs/ffmpeg; ln -sf "$(command -v ffprobe)" $T2/nojs/ffprobe
printf '#!/bin/sh\necho "deno 2.5.6 (stable, release, x86_64-unknown-linux-gnu)"\n' > $T2/withjs/deno
chmod +x $T2/nojs/yt-dlp $T2/withjs/yt-dlp $T2/withjs/deno
printf 'msx_port = 18779\r\n' > $T2/cfg/picoamp.ini
: > $T2/ytlog
out=$(PICOAMP_TOOLS=$PWD/$T2/nojs PICOAMP_TOOLS_ONLY=1 PICOAMP_CONFIG=$T2/cfg PICOAMP_MUSIC=$PWD/$T/Music PICOAMP_MOVIES=$PWD/$T2/movies FAKE_YTDLP_LOG=$PWD/$T2/ytlog timeout 60 $BIN "movietools; movie https://www.youtube.com/watch?v=jscheck; moviewait" 2>&1)
check "youtube's JavaScript: none: the message says Get Deno" "$out" "YouTube needs Deno for yt-dlp now: PicoAmp's movie window, Get Deno"
out=$(PICOAMP_TOOLS=$PWD/$T2/withjs PICOAMP_CONFIG=$T2/cfg PICOAMP_MUSIC=$PWD/$T/Music PICOAMP_MOVIES=$PWD/$T2/movies FAKE_YTDLP_LOG=$PWD/$T2/ytlog timeout 60 $BIN "movietools; movie https://www.youtube.com/watch?v=jscheck; moviewait" 2>&1)
check "youtube's JavaScript: Deno: it is fetched" "$out" "^movie phase=4 "
check "youtube's JavaScript: yt-dlp is told Deno's path" "$(cat $T2/ytlog)" "--js-runtimes deno:$PWD/$T2/withjs/deno"

# PicoTube's USB cable: PicoAmp as the cartridge's ESP (a pty for the USB serial port)
usb=$(python3 tests/usb_cart.py $BIN $T/cfg 18778 2>&1)
echo "$usb" | sed 's/^/    usb: /' | head -30
check "usb: the cartridge's hello is answered" "$usb" "^hello ok$"
check "usb: the network is open" "$usb" "^netstate 0 \[2\]$"
check "usb: DNS" "$usb" "^dns 0 127.0.0.1$"
check "usb: DNS, no such host" "$usb" "^dnsbad 2$"
check "usb: TCP to PicoAmp" "$usb" "^open 0 \[1\]$"
check "usb: the request sent" "$usb" "^send 0$"
check "usb: its answer" "$usb" "^http HTTP/1.0 200 OK length True$"
check "usb: all 2 MB, then the end" "$usb" "^rcv end rc 11 bytes 2097152$"
check "usb: closed" "$usb" "^close 0$"
check "usb: closed twice: not open" "$usb" "^closeagain 11$"
check "usb: a refused connection" "$usb" "^refused 3$"
check "usb: no TLS" "$usb" "^tls 3$"
check "usb: UDP (SSDP's way)" "$usb" "^udprcv 0 HTTP/1.1 200 OK True$"
check "usb: an unknown request" "$usb" "^unknown 1$"
check "usb: PicoAmp says it was connected" "$usb" "^usb connected=0 requests=[0-9]*"

# the game link: the MSX on the cable as the keyboard and joystick of the blueMSX core in
# PicoAmp (retrohost.c), with a test ROM whose backdrop shows what is pressed. Needs the
# core built for Linux: GAME_CORE=.../bluemsx_libretro.so (its system folder next to it)
if [ -n "$GAME_CORE" ] && [ -f "$GAME_CORE" ]; then
G=build/test/game
rm -rf $G; mkdir -p $G/cfg $G/games
cp tests/keytest.rom "$G/games/Key test.rom"
for g in "Nemesis 2.rom" "readme.txt"; do : > "$G/games/$g"; done
printf "[games]\r\ngames = $PWD/$G/games\r\ngame_core = $GAME_CORE\r\n" > $G/cfg/picoamp.ini
game=$(timeout 120 python3 tests/game_cart.py $BIN $G/cfg $PWD/$G/shot 2>&1)
check "game: the hello" "$game" "^hello ok$"
check "game: the list, sorted, games only" "$game" "^list 0 2 games Key test.rom|Nemesis 2.rom$"
check "game: the MSX's hello again (a reset) is answered" "$game" "^rehello ok$"
check "game: no such game" "$game" "^badgame 2 No such game$"
check "game: the core starts the game" "$game" "^start 1 Key test.rom$"
check "game: its pictures" "$game" "^gameshot ok"
check "game: nothing pressed" "$game" "^colour 1 magenta$"
check "game: the MSX's A key" "$game" "^colour 2 red$"
check "game: the MSX's joystick up" "$game" "^colour 3 green$"
check "game: the MSX's joystick button A" "$game" "^colour 4 blue$"
check "game: stopped" "$game" "^stop 0 2 games$"
else
echo "skip game link (no GAME_CORE)"
fi

# the game link console (the link firmware): its hello opens the menu, the MSX's keys choose the game
# and the machine (MSX2 with C-BIOS, a 512 KB mapper, MSX-MUSIC), start it, and open the menu again
if [ -n "$GAME_CORE" ] && [ -f "$GAME_CORE" ]; then
C=build/test/console
rm -rf $C; mkdir -p $C/cfg $C/games $C/core
cp "$GAME_CORE" $C/core/; cp -r "$(dirname "$GAME_CORE")/system" $C/core/
rm -rf "$C/core/system/bluemsx/Machines/PicoAmp Link"
cp tests/keytest.rom "$C/games/Key test.rom"; : > "$C/games/Nemesis 2.rom"
printf "[games]\r\ngames = $PWD/$C/games\r\ngame_core = $PWD/$C/core/$(basename "$GAME_CORE")\r\n" > $C/cfg/picoamp.ini
con=$(timeout 150 python3 tests/console_cart.py $BIN $C/cfg $PWD/$C/shot $PWD/$C/core/system/bluemsx/Machines 2>&1)
check "console: its hello opens the menu" "$con" "^console 6 The menu on the PC$"
check "console: the menu, shown" "$con" "^shot 1 320x240 menu$"
check "console: the machine made (MSX2 C-BIOS, 512 KB in its place, MSX-MUSIC in slot B made expanded)" "$con" "^machine version=V9938 .*3 2 0 64 22 .*2 0 2 2 78 \"Machines/MSX2+ - C-BIOS/cbios_music.rom\""
check "console: the game runs (nothing pressed)" "$con" "^shot 3 272x240 magenta$"
check "console: the MSX's A key" "$con" "^shot 4 272x240 red$"
check "console: the MSX's joystick" "$con" "^shot 5 272x240 green$"
check "console: SELECT + STOP held: the menu again, the game paused" "$con" "^menu again Menu (Key test.rom paused)$"
check "console: the menu shown again" "$con" "^shot 6 320x240 menu$"
check "console: its settings kept" "$(cat $C/cfg/gamelink.ini 2>/dev/null)" "^fmpac = 1"
else
echo "skip game link console (no GAME_CORE)"
fi

# the console's openMSX choice (V9990, network): its arguments and keys (a stand-in for openMSX)
# the console's newer parts: folders, cartridge 2, the link lost and back, the MSX reset, None (BASIC)
C2=build/test/console2
rm -rf $C2; mkdir -p $C2/cfg $C2/games/More $C2/core
cp "$GAME_CORE" $C2/core/; cp -r "$(dirname "$GAME_CORE")/system" $C2/core/
rm -rf "$C2/core/system/bluemsx/Machines/PicoAmp Link"
cp tests/keytest.rom "$C2/games/Key test.rom"; cp tests/keytest.rom "$C2/games/More/Key test 2.rom"
printf "[games]\r\ngames = $PWD/$C2/games\r\ngame_core = $PWD/$C2/core/$(basename "$GAME_CORE")\r\n" > $C2/cfg/picoamp.ini
c2=$(timeout 150 python3 tests/console2_cart.py $BIN $PWD/$C2/cfg $PWD/$C2/core/system/bluemsx/Machines 2>&1)
check "console: the game from a subfolder (a whole path)" "$c2" "^game games/More/Key test 2.rom$"
check "console: cartridge 2" "$c2" "^cart2 Key test.rom$"
check "console: it plays (cartridge 2 in slot B, the SCC then left out)" "$c2" "^playing Key test 2.rom$"
check "console: the MSX not heard: the game waits" "$c2" "^lost Link lost (Key test 2.rom waits)$"
check "console: the MSX back: the game on" "$c2" "^back Key test 2.rom$"
check "console: the MSX reset: the game stops, the menu" "$c2" "^reset The MSX was reset: the menu$"
check "console: None (BASIC)" "$c2" "^none ''$"

# the mouse: LINK.ROM's mouse in port A to the blueMSX core's port 1 (mousetest.rom shows what it reads)
M=build/test/mouse
rm -rf $M; mkdir -p $M/cfg $M/games $M/core
cp "$GAME_CORE" $M/core/; cp -r "$(dirname "$GAME_CORE")/system" $M/core/
rm -rf "$M/core/system/bluemsx/Machines/PicoAmp Link"
cp tests/mousetest.rom "$M/games/Mouse test.rom"
printf "[games]\r\ngames = $PWD/$M/games\r\ngame_core = $PWD/$M/core/$(basename "$GAME_CORE")\r\n" > $M/cfg/picoamp.ini
printf "game = $PWD/$M/games/Mouse test.rom\r\n" > $M/cfg/gamelink.ini
ms=$(timeout 150 python3 tests/mouse_cart.py $BIN $PWD/$M/cfg $PWD/$M/s 2>&1)
check "mouse: the game runs" "$ms" "^playing Mouse test.rom$"
check "mouse: at rest (magenta)" "$ms" "^shot 1 272x240 magenta$"
check "mouse: moved right (red)" "$ms" "^shot 2 272x240 red$"
check "mouse: moved down (green)" "$ms" "^shot 3 272x240 green$"
check "mouse: its left button (blue)" "$ms" "^shot 4 272x240 blue$"
check "mouse: none chosen (saved)" "$ms" "^mouse '3'$"
check "mouse: none: a joystick port again (255: red)" "$ms" "^shot 5 272x240 red$"

# PicoAmp for MSX's K page: its own menu, the PC's values, the files, Start, the menu again, back
KM=build/test/kmenu
rm -rf $KM; mkdir -p $KM/cfg $KM/games/More $KM/core
cp "$GAME_CORE" $KM/core/; cp -r "$(dirname "$GAME_CORE")/system" $KM/core/
rm -rf "$KM/core/system/bluemsx/Machines/PicoAmp Link"
cp tests/keytest.rom "$KM/games/Key test.rom"; cp tests/keytest.rom "$KM/games/More/Key test 2.rom"
printf "[games]\r\ngames = $PWD/$KM/games\r\ngame_core = $PWD/$KM/core/$(basename "$GAME_CORE")\r\n" > $KM/cfg/picoamp.ini
km=$(timeout 120 python3 tests/kmenu_cart.py $BIN $PWD/$KM/cfg 2>&1)
check "K page: the values (the console opens)" "$km" "^items 25 first \[0, 2, 3, 4, 5, 6\] playing 0 menu 1$"
check "K page: values as text" "$km" "^machine MSX2+ - C-BIOS | game None (BASIC)$"
check "K page: a value changed, and back" "$km" "^scc back off$"
check "K page: a list, at the one chosen" "$km" "^list (4, 0, 0, 'games', \['None (BASIC)', '\[..\] the folder above', '\[More\]', 'Key test.rom'\])$"
check "K page: into a folder" "$km" "^into (3, 0, 0, 'More', "
check "K page: a file chosen" "$km" "^game Key test 2.rom$"
check "K page: the menu (the game waits)" "$km" "^menu Menu (Key test 2.rom paused) playing 1 reset shown True$"
check "K page: back to the game" "$km" "^back Key test 2.rom$"
check "K page: back to PicoAmp (the game goes on)" "$km" "^left Key test 2.rom$"
check "K page: the window's bar follows the MSX's cursor" "$km" "^bar follows 5 pcver"
check "K page: a key in the window: the MSX is told (its bar on Reset, one more)" "$km" "^window moved 1 pcver 1$"

O=build/test/omsx
rm -rf $O; mkdir -p $O/cfg $O/games
cp tests/keytest.rom "$O/games/Key test.rom"
printf "[games]\r\ngames = $PWD/$O/games\r\nopenmsx = $PWD/tests/fake_tools/openmsx\r\n" > $O/cfg/picoamp.ini
printf "emulator = 1\r\nmachine = Philips_NMS_8245\r\nv9990 = 1\r\nnetwork = 1\r\nscc = 2\r\nmapper = 6\r\nmoonsound = 1\r\ngame = Key test.rom\r\nhd = nextor.dsk\r\n" > $O/cfg/gamelink.ini
: > $O/omsx.log
om=$(timeout 60 python3 tests/omsx_cart.py $BIN $O/cfg $PWD/$O/omsx.log 2>&1)
check "console openMSX: started with the machine and extensions" "$om" "args -control stdio -machine Philips_NMS_8245 -ext ram4mb -ext scc+ -ext moonsound -ext gfx9000 -ext ide -hda nextor.dsk Key test.rom;<openmsx-control>;<command>set renderer SDLGL-PP</command>;<command>if {\[set renderer\] eq {none}} {set renderer SDL}</command>;<command>set renderer</command>;<command>set power on</command>;"
check "console openMSX: the menu's Enter not passed on; A and the joystick (cursor right) are" "$om" "<command>set power on</command>;<command>keymatrixdown 2 0x40</command>;<command>keymatrixdown 8 0x80</command>;<command>keymatrixup 2 0x40</command>;<command>keymatrixup 8 0x80</command>;"
check "console openMSX: its state" "$om" "^state Key test.rom$"

# the WiFi's limit: a busy movie (noise) at most 64 KB a second, the same without it more
ffmpeg -loglevel error -y -f lavfi -i "testsrc2=size=320x240:rate=25,noise=alls=80:allf=t+u" -f lavfi -i "sine=f=440:d=8" \
    -t 8 -c:v libx264 -pix_fmt yuv420p -c:a aac "$T/Busy.mp4"
rm -f "$T/movies/Busy"*.PTV
out=$(run "moviewifi off; movie $PWD/$T/Busy.mp4; moviewait")
cp "$T/movies/Busy.PTV" "$T/busy_free.ptv" 2>/dev/null; rm -f "$T/movies/Busy"*.PTV
out=$(run "moviewifi 64; movie $PWD/$T/Busy.mp4; moviewait; moviewifi 64")
free=$(python3 tests/ptv_check.py --rate "$T/busy_free.ptv" | tail -1)
lim=$(python3 tests/ptv_check.py --rate "$T/movies/Busy.PTV" | tail -1)
echo "busy: free $free, limited $lim"
check "the WiFi's limit: without it a busy movie needs more" "$free" "^rate [1-9][0-9][0-9] "
check "the WiFi's limit: about 64 KB/s (the index, its start; any second under 80)" "$lim" "^rate 6[0-7] most [0-7][0-9]$"
check "the note: the limit, the sound, the average" "$(python3 tests/ptv_check.py --note "$T/movies/Busy.PTV")" "^note sound 96 limit 64 avg 6[0-9] light 0$"
check "the note: no limit" "$(python3 tests/ptv_check.py --note "$T/busy_free.ptv")" "^note sound 96 limit 0 avg [1-9][0-9][0-9] light 0$"
check "the WiFi's limit: still a whole movie" "$(python3 tests/ptv_check.py "$T/movies/Busy.PTV")" "^version 2 sound 1 pictures 200 .* index ok"
check "youtube: done, its name" "$yt" "^status done 100 1 6000|Unicode Test Video s01|Done"
check "youtube: the sound at 96 kbit/s" "$(python3 tests/ptv_check.py --kbps "$T/movies/Unicode Test Video s01.PTV")" "kbps 96 screen 8"
check "youtube: PicoTube's choices: SCREEN 5, 64 kbit/s" "$(python3 tests/ptv_check.py --kbps $T/yt_opts.ptv)" "kbps 64 screen 5"
check "youtube: its note says how it was made" "$(python3 tests/ptv_check.py --note $T/yt_opts.ptv)" "^note sound 64 limit 48 avg [1-9][0-9]* light 1$"
[ $fail = 0 ] && echo "all checks passed" || { echo "some checks FAILED"; exit 1; }
