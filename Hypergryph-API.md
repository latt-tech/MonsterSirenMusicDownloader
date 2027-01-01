# 塞壬唱片（鹰角网络）公开接口整理

Base URL：`https://monster-siren.hypergryph.com/api`

## 通用请求头

```
Accept: application/json, text/plain, */*
Accept-Language: zh-CN,zh;q=0.9,en;q=0.8
Referer: https://monster-siren.hypergryph.com/
User-Agent: Mozilla/5.0
```

所有接口均为 `GET`，返回 UTF-8 JSON，顶层包含 `code`（正常为 `0`）和 `data`。

---

## 1. 获取全部歌曲

`GET https://monster-siren.hypergryph.com/api/songs`

返回结构：`data.list` 为歌曲数组（实测约 946 首）。

```json
{
  "code": 0,
  "data": {
    "list": [
      {
        "cid": "232224",
        "name": "Innocence",
        "albumCid": "7762",
        "artists": ["塞壬唱片-MSR"]
      }
    ]
  }
}
```

说明：
- 列表里**只有 `cid`、`name`、`albumCid`、`artists` 四个字段**。
- **不包含专辑名 `albumName` 和封面 `coverUrl`**。专辑名需拿 `albumCid` 去 `/albums` 映射。
- 歌手字段名为 `artists`。

---

## 2. 获取单曲详情

`GET https://monster-siren.hypergryph.com/api/song/{cid}`

示例：`GET https://monster-siren.hypergryph.com/api/song/232224`

```json
{
  "code": 0,
  "data": {
    "cid": "232224",
    "name": "Innocence",
    "albumCid": "7762",
    "sourceUrl": "https://res01.hycdn.cn/.../audio/20260430/ad9bf0b9ea6ca69a4d97cf479101b65f.wav",
    "lyricUrl": "https://web.hycdn.cn/siren/lyric/20260430/f9b26e4c0c578194e2f9bfd553f4b991.lrc",
    "mvUrl": null,
    "mvCoverUrl": null,
    "artists": ["塞壬唱片-MSR"]
  }
}
```

字段说明：

| 字段 | 类型 | 说明 |
|---|---|---|
| `cid` | string | 歌曲 ID |
| `name` | string | 歌名 |
| `albumCid` | string | 所属专辑 ID（无专辑名字段） |
| `sourceUrl` | string | 音频文件直链。扩展名可能是 `.wav`、`.flac` 或 `.mp3`，需按 URL 解析，不要写死后缀 |
| `lyricUrl` | string | LRC 歌词文件地址（标准时间轴文本，如 `[00:23.292]How many winters...`） |
| `mvUrl` | string/null | MV 视频地址，多数歌曲为 `null` |
| `mvCoverUrl` | string/null | MV 封面，多数为 `null`（**不要当作专辑封面使用**） |
| `artists` | string[] | 歌手列表 |

---

## 3. 获取全部专辑

`GET https://monster-siren.hypergryph.com/api/albums`

返回结构：**`data` 直接就是数组**（不是 `data.list`），实测约 307 张。

```json
{
  "code": 0,
  "data": [
    {
      "cid": "7762",
      "name": "Innocence",
      "coverUrl": "https://web.hycdn.cn/siren/pic/....png",
      "artistes": ["塞壬唱片-MSR"]
    }
  ]
}
```

说明：
- `cid` 对应歌曲里的 `albumCid`，用来映射专辑名 `name`。
- 封面 URL 为 `coverUrl`，同一专辑下的多首歌曲共用同一张封面。
- 注意歌手字段拼写为 **`artistes`**（与歌曲接口的 `artists` 不同）。

---

## 4. 获取单张专辑详情

`GET https://monster-siren.hypergryph.com/api/album/{albumCid}/detail`

示例：`GET https://monster-siren.hypergryph.com/api/album/6660/detail`

返回结构：`data` 为对象。

| 字段 | 类型 | 说明 |
|---|---|---|
| `cid` | string | 专辑 ID |
| `name` | string | 专辑名 |
| `intro` | string | 专辑介绍 |
| `belong` | string | 归属标识（如 `塞壬唱片-MSR`） |
| `coverUrl` | string | 专辑封面图 URL |
| `coverDeUrl` | string | 封面装饰图 URL |
| `songs` | array | 专辑曲目列表：`[{ "cid": "...", "name": "...", "artistes": [...] }]`（不含音频 `sourceUrl`，播放/下载需再调 `/song/{cid}`） |

> **注意**：`GET /api/album/{albumCid}`（不带 `/detail`）会返回 **404**，正确端点必须带 `/detail`。

---

## 5. 静态资源 CDN（直接 GET，无额外鉴权）

| 资源类型 | 域名与路径特征 | 说明 |
|---|---|---|
| 专辑封面 | `https://web.hycdn.cn/siren/pic/...`（`.png` 或 `.jpg`） | 建议按 `albumCid` 本地缓存，同专辑复用 |
| 音频文件 | `https://res01.hycdn.cn/.../siren/audio/....<ext>` | 较大，建议流式/分块下载到文件 |
| 歌词文件 | `https://web.hycdn.cn/siren/lyric/....lrc` | 标准 LRC 格式文本 |

---

## 推荐取数流程

1. 调 `/songs` 获取全量歌曲列表（含 `cid`、`albumCid`、`name`、`artists`）。
2. 调 `/albums` 建立 `albumCid -> { name, coverUrl }` 映射，解决专辑名与封面缺失。
3. 需要播放或下载时，按 `cid` 调 `/song/{cid}` 获取 `sourceUrl`（并从 URL 提取真实音频后缀）与 `lyricUrl`。
4. 如需某张专辑的介绍文案 `intro` 或精确曲目表，再调 `/album/{albumCid}/detail`。
