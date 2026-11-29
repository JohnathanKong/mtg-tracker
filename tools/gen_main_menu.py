#!/usr/bin/env python3
"""Install exact native RGB565+alpha menu shells from approved reference."""
from pathlib import Path
import hashlib
import base64
import sys
import zlib
root=Path(__file__).resolve().parents[1]
raw=zlib.decompress((root/"assets/main_menu.bin.zlib").read_bytes())
assert len(raw)==2*360*360*3
assert hashlib.sha256(raw).hexdigest()=="81e7ce9f62ac8e1a53c500b0b85ff92ce1d7cbbdefa589f4b2238b9063804e90"
output=Path(sys.argv[1]) if len(sys.argv)>1 else root/"main"
output.mkdir(parents=True,exist_ok=True)
# Supersampled aperture correction traced along the actual inner gold
# rim. Only alpha changes: every original frame, title and button pixel
# remains in the source asset. Remove the sample dragon fringe.
mask=zlib.decompress(base64.b64decode("eNrt3W11s1gUBtArAQlIQAISkIAEJCAhEnCQOEBCJEQCEvrSrJlppzNpIB8nEPb+2dWsZj09PefeCzQfHwAAAAAAAAAAAAAAAAAAAAAAAAAAsCJ9uzL70wozLtMKZWXbDzKOkVfLD3vtGX+FXe/6pYY8NOm9lIuMepelt1MvbjT2RXpL9aJa9alK7yprF5P00GbpjWW7ZcR8yNOby7vXp3ws0wYUr156tGkj6pd25iptRvW6eXjM04YUrwq6S9vymqCHOm1NdnxBzyhSEvTzF81Z2qLsEBtzk7YqcssyFCkJ+vlnc1nastpy7p2CPqbNizjAO2ZyDujRJzF/OlhpvMOGRcwxQVcC/lv+xEOlWrwRp3eNcP8VtP3JmvcrvWB/ap6x1MjlGrFfsdQIWd0dhBqxurPdvqB8bM6lRCNm4U6eEbPQkXPMLHR6FDIL7bdDZuFJkle0TuliWvRJOYeolHOMXjnHrDmU8zpGoXKOGYXKOWQUKueYUaicQ0ahco45uFPOIQWtnGMKWjmHFLRyjilo5RxS0Mo5pqCVc0hBK+eYglbOIQWtnGMK2kXum8y++dwNdbeZeddMJ7HbzLzJv5TYbbLBFFzeJDQFYyahKRgyCU3BmEloCoZMwkFYIZPQI5kxjaOV1V2NwzOZMabeMpOL6i6NMRgiNwZjnIzBEDtjMERpDMYYjMEQe2MwRGsMLqZBG4MxW29jMGQFbQzGDEJjMGYQGoMxg9AYjBmExmDMIBTRQ/TuRArRWW4sYsEh55icLetiFnZyjsm5FtFD5G6tiyHnReQsoJiNioBicvY/iB9k0J+X0J8diz5Gtv59Sr6G3rb2/WBWHz8+Tm2+9pz3yw75n+ubx2bZUTfrPa+rfpzp9vWCH3O8dl63tM/wKMuybttd3/f/t1Aav9y1bTt+09Kqe7f461b5mNqY3b7v534yyZJS7xdzHbYoz5r2bIy1v1C0t35g4jn1ZvwRr2gvV2vkhkfoy6rtzil9VtNnOX2vp+JbmvtHZzn9HzCMP3d8A1VZFpNroPl6y/vxlQ/dpsxbcJwDvhjbK/KcXOoXXX7XQ79ry4lr9wk3jGZ3B/zejv3YjK6FNOHRtms776LbaMA//u5/XVVOeMa7+3Ux0JxEPCHqCUulX27MrffCnRb1lNcW+sW9UU96sG2nX9wb9aQnvI/6xXxdNnMM/mfFke/0iymPXbZfSVfTEhu+deiqF+HUPWc98azuq3P89avJWl151hbmc3OeHaa/4Pzx82Unudk7+ryYdcrYnq8PcUOffuq3AwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABvyB+5JpK8="))
n=360*360
assert len(mask)==n
clean=bytearray(raw)
for i in range(2):
    start=(i*3+2)*n
    clean[start:start+n]=bytes(map(min,raw[start:start+n],mask))
assert hashlib.sha256(clean).hexdigest()=="dcda8b16d7a1c0a4cddd596b1ec848d5c7da99c3a707d6545ba0334a1770327e"
(output/"main_menu.bin").write_bytes(clean)
