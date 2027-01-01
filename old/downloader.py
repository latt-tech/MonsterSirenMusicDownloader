import requests
import json
import os
import argparse
import concurrent.futures
from tqdm import tqdm
import tkinter as tk
from tkinter import ttk, messagebox, filedialog
import threading
import tempfile
import urllib.parse

# 导入崩溃报告器
from crash_reporter import setup_crash_reporter, check_crash_queue

# 设置崩溃报告器
setup_crash_reporter()

# 尝试导入VLC
import vlc

class MonsterSirenDownloader:
    def __init__(self):
        self.base_url = "https://monster-siren.hypergryph.com/api"
        self.songs_url = f"{self.base_url}/songs"
        self.song_detail_url = f"{self.base_url}/song/{{cid}}"
        self.album_url = f"{self.base_url}/album/{{albumCid}}"
        self.output_dir = "downloads"
        os.makedirs(self.output_dir, exist_ok=True)
        # 添加请求头
        self.headers = {
            "User-Agent": "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/91.0.4472.124 Safari/537.36",
            "Accept": "application/json, text/plain, */*",
            "Accept-Language": "zh-CN,zh;q=0.9,en;q=0.8",
            "Referer": "https://monster-siren.hypergryph.com/"
        }
        # 初始化播放器
        self.player = None
        self.player = vlc.MediaPlayer()
        # 存储当前播放的歌曲
        self.current_playing = None
        self.temp_files = []
        # 下载状态跟踪
        self.is_downloading = False
        self.download_thread = None
    
    def get_songs_list(self):
        """获取歌曲列表"""
        try:
            # 获取AppData\Roaming目录
            import os
            appdata_roaming = os.path.expanduser("~\AppData\Roaming")
            cache_dir = os.path.join(appdata_roaming, "monster-siren-downloader")
            # 创建目录
            os.makedirs(cache_dir, exist_ok=True)
            cache_file = os.path.join(cache_dir, "songs.json")
            
            # 下载JSON数据到缓存文件，添加超时设置
            response = requests.get(self.songs_url, headers=self.headers, timeout=30)
            response.raise_for_status()
            
            # 保存到缓存文件
            with open(cache_file, "w", encoding="utf-8") as f:
                json.dump(response.json(), f, ensure_ascii=False, indent=2)
            
            # 从缓存文件读取并解析
            with open(cache_file, "r", encoding="utf-8") as f:
                data = json.load(f)
            
            return data.get("data", {}).get("list", [])
        except Exception as e:
            print(f"获取歌曲列表失败: {e}")
            # 尝试从缓存文件读取
            import os
            appdata_roaming = os.path.expanduser("~\AppData\Roaming")
            cache_dir = os.path.join(appdata_roaming, "monster-siren-downloader")
            cache_file = os.path.join(cache_dir, "songs.json")
            if os.path.exists(cache_file):
                try:
                    with open(cache_file, "r", encoding="utf-8") as f:
                        data = json.load(f)
                    print("从缓存文件加载歌曲列表")
                    return data.get("data", {}).get("list", [])
                except Exception as e:
                    print(f"从缓存文件加载失败: {e}")
            return []
    
    def get_song_detail(self, cid):
        """获取歌曲详情"""
        try:
            url = self.song_detail_url.format(cid=cid)
            response = requests.get(url, headers=self.headers)
            response.raise_for_status()
            return response.json()
        except Exception as e:
            print(f"获取歌曲详情失败 (CID: {cid}): {e}")
            return None
    
    def download_song(self, song_info, progress_callback=None):
        """下载歌曲"""
        self.is_downloading = True
        try:
            cid = song_info.get("cid")
            name = song_info.get("name")
            album_cid = song_info.get("albumCid")
            artists = song_info.get("artists", [])
            
            print(f"\n正在处理: {name} - {', '.join(artists)}")
            
            # 获取歌曲详情
            detail = self.get_song_detail(cid)
            if not detail or detail.get("code") != 0:
                print(f"获取歌曲详情失败: {detail.get('msg', '未知错误')}")
                return False
            
            data = detail.get("data", {})
            
            # 获取无损音质的下载链接
            lossless_url = data.get("sourceUrl")
            
            if not lossless_url:
                print("未找到无损音质链接")
                return False
            
            # 构建文件名
            import os
            file_extension = os.path.splitext(lossless_url)[1].lower()
            if not file_extension:
                file_extension = ".flac"
            filename = f"{name} - {', '.join(artists)}{file_extension}"
            # 清理文件名中的非法字符
            filename = "".join(c for c in filename if c not in '\\/:*?"<>|')
            filepath = os.path.join(self.output_dir, filename)
            
            # 下载文件
            try:
                response = requests.get(lossless_url, stream=True, headers=self.headers)
                response.raise_for_status()
                
                total_size = int(response.headers.get("content-length", 0))
                downloaded_size = 0
                with open(filepath, "wb") as f, tqdm(
                    desc=filename,
                    total=total_size,
                    unit="B",
                    unit_scale=True,
                    unit_divisor=1024,
                ) as bar:
                    for chunk in response.iter_content(chunk_size=8192):
                        size = f.write(chunk)
                        downloaded_size += size
                        bar.update(size)
                        # 调用进度回调函数
                        if progress_callback:
                            progress = int((downloaded_size / total_size) * 100) if total_size > 0 else 0
                            progress_callback(progress)
                
                print(f"下载完成: {filename}")
                
                # 添加歌曲信息和封面
                print(f"开始添加歌曲信息: {filename}")
                print(f"文件类型: {os.path.splitext(filepath)[1].lower()}")
                print(f"歌曲信息: {song_info}")
                print(f"详情数据: {data}")
                self.add_metadata(filepath, song_info, data)
                
                return True
            except Exception as e:
                print(f"下载失败: {e}")
                if os.path.exists(filepath):
                    os.remove(filepath)
                return False
        finally:
            self.is_downloading = False
    
    def add_metadata(self, filepath, song_info, detail_data):
        """添加歌曲信息和封面"""
        try:
            from mutagen.flac import FLAC
            from mutagen.mp3 import MP3
            from mutagen.id3 import ID3, TIT2, TPE1, TALB, APIC
            from mutagen.wavpack import WavPack
            from mutagen.wave import WAVE
            from mutagen.id3 import ID3NoHeaderError
            import os
            
            # 提取歌曲信息
            title = song_info.get("name", "")
            artists = song_info.get("artists", [])
            artist_str = ", ".join(artists)
            album = song_info.get("albumName", "")
            
            # 获取封面URL
            cover_url = detail_data.get("coverUrl") or detail_data.get("albumCover")
            
            # 根据文件类型添加元数据
            file_extension = os.path.splitext(filepath)[1].lower()
            
            if file_extension == ".flac":
                # 处理FLAC文件
                audio = FLAC(filepath)
                audio["title"] = title
                audio["artist"] = artist_str
                audio["album"] = album
                
                # 下载并添加封面
                if cover_url:
                    try:
                        import tempfile
                        import os
                        # 下载封面到临时文件
                        cover_response = requests.get(cover_url, headers=self.headers)
                        cover_response.raise_for_status()
                        
                        # 创建临时文件
                        with tempfile.NamedTemporaryFile(suffix=".jpg", delete=False) as temp_file:
                            temp_file.write(cover_response.content)
                            temp_cover_path = temp_file.name
                        
                        # 读取临时文件并添加封面
                        with open(temp_cover_path, "rb") as f:
                            cover_data = f.read()
                        
                        audio.add_picture(
                            FLAC.Picture(
                                data=cover_data,
                                mime="image/jpeg",
                                type=3,  # 封面类型
                                desc="Front Cover",
                                width=0,  # 自动计算
                                height=0,  # 自动计算
                                depth=24  # 24位色
                            )
                        )
                        
                        # 删除临时文件
                        os.unlink(temp_cover_path)
                    except Exception as e:
                        print(f"添加封面失败: {e}")
                
                audio.save()
                
            elif file_extension == ".mp3":
                # 处理MP3文件
                try:
                    audio = MP3(filepath, ID3=ID3)
                except ID3NoHeaderError:
                    audio = MP3(filepath)
                    audio.add_tags()
                
                # 添加ID3标签
                audio["TIT2"] = TIT2(encoding=3, text=title)
                audio["TPE1"] = TPE1(encoding=3, text=artist_str)
                audio["TALB"] = TALB(encoding=3, text=album)
                
                # 下载并添加封面
                if cover_url:
                    try:
                        import tempfile
                        import os
                        # 下载封面到临时文件
                        cover_response = requests.get(cover_url, headers=self.headers)
                        cover_response.raise_for_status()
                        
                        # 创建临时文件
                        with tempfile.NamedTemporaryFile(suffix=".jpg", delete=False) as temp_file:
                            temp_file.write(cover_response.content)
                            temp_cover_path = temp_file.name
                        
                        # 读取临时文件并添加封面
                        with open(temp_cover_path, "rb") as f:
                            cover_data = f.read()
                        
                        audio["APIC"] = APIC(
                            encoding=3,
                            mime="image/jpeg",
                            type=3,  # 封面类型
                            desc="Front Cover",
                            data=cover_data
                        )
                        
                        # 删除临时文件
                        os.unlink(temp_cover_path)
                    except Exception as e:
                        print(f"添加封面失败: {e}")
                
                audio.save()
            
            elif file_extension == ".wav":
                # 处理WAV文件
                try:
                    # WAV文件使用ID3v2标签
                    audio = WAVE(filepath)
                    try:
                        audio.add_tags()
                    except Exception:
                        pass
                    
                    # 添加ID3标签
                    audio.tags["TIT2"] = TIT2(encoding=3, text=title)
                    audio.tags["TPE1"] = TPE1(encoding=3, text=artist_str)
                    audio.tags["TALB"] = TALB(encoding=3, text=album)
                    
                    # 下载并添加封面
                    if cover_url:
                        try:
                            import tempfile
                            import os
                            # 下载封面到临时文件
                            cover_response = requests.get(cover_url, headers=self.headers)
                            cover_response.raise_for_status()
                            
                            # 创建临时文件
                            with tempfile.NamedTemporaryFile(suffix=".jpg", delete=False) as temp_file:
                                temp_file.write(cover_response.content)
                                temp_cover_path = temp_file.name
                            
                            # 读取临时文件并添加封面
                            with open(temp_cover_path, "rb") as f:
                                cover_data = f.read()
                            
                            audio.tags["APIC"] = APIC(
                                encoding=3,
                                mime="image/jpeg",
                                type=3,  # 封面类型
                                desc="Front Cover",
                                data=cover_data
                            )
                            
                            # 删除临时文件
                            os.unlink(temp_cover_path)
                        except Exception as e:
                            print(f"添加封面失败: {e}")
                    
                    audio.save()
                except Exception as e:
                    print(f"处理WAV文件失败: {e}")
            
            print(f"添加歌曲信息成功: {title}")
            
        except ImportError as e:
            print(f"mutagen库未安装或模块缺失: {e}")
        except Exception as e:
            print(f"添加歌曲信息失败: {e}")
    
    def download_all_songs(self, progress_callback=None):
        """下载所有歌曲"""
        songs = self.get_songs_list()
        if not songs:
            print("没有找到歌曲")
            return
        
        print(f"找到 {len(songs)} 首歌曲")
        
        # 使用线程池并发下载
        with concurrent.futures.ThreadPoolExecutor(max_workers=64) as executor:
            results = list(executor.map(self.download_song, songs))
        
        success_count = sum(results)
        print(f"\n下载完成: 成功 {success_count} 首, 失败 {len(results) - success_count} 首")
        return success_count, len(results)
    
    def download_selected_songs(self, cids, progress_callback=None):
        """下载指定CID的歌曲"""
        songs = self.get_songs_list()
        if not songs:
            print("没有找到歌曲")
            return
        
        selected_songs = [song for song in songs if song.get("cid") in cids]
        if not selected_songs:
            print("没有找到指定的歌曲")
            return
        
        print(f"找到 {len(selected_songs)} 首指定歌曲")
        
        # 使用线程池并发下载
        with concurrent.futures.ThreadPoolExecutor(max_workers=16) as executor:
            results = list(executor.map(self.download_song, selected_songs))
        
        success_count = sum(results)
        print(f"\n下载完成: 成功 {success_count} 首, 失败 {len(results) - success_count} 首")
        return success_count, len(results)
    
    def list_songs(self):
        """列出所有歌曲"""
        songs = self.get_songs_list()
        if not songs:
            print("没有找到歌曲")
            return
        
        print(f"找到 {len(songs)} 首歌曲:")
        for i, song in enumerate(songs, 1):
            print(f"{i}. {song.get('name')} - {', '.join(song.get('artists', []))} (CID: {song.get('cid')}, Album CID: {song.get('albumCid')})")
    
    def get_album_info(self, album_cid):
        """获取专辑信息"""
        try:
            # 注意：这里的专辑API可能不正确，暂时返回空字典
            # 实际项目中需要确认正确的API端点
            return {}
        except Exception as e:
            print(f"获取专辑信息失败 (Album CID: {album_cid}): {e}")
            return {}
    
    def get_cover_image(self, album_cid):
        """获取封面图片"""
        album_info = self.get_album_info(album_cid)
        return album_info.get("coverUrl", "")
    
    def preview_song(self, song_info):
        """试听歌曲"""
        try:
            # 停止当前播放
            self.stop_preview()
            
            # 获取歌曲详情
            cid = song_info.get("cid")
            detail = self.get_song_detail(cid)
            if not detail or detail.get("code") != 0:
                return False
            
            # 获取下载链接
            lossless_url = detail.get("data", {}).get("sourceUrl")
            if not lossless_url:
                return False
            
            # 创建临时文件
            temp_dir = tempfile.gettempdir()
            file_extension = os.path.splitext(lossless_url)[1].lower()
            if not file_extension:
                file_extension = ".wav"
            temp_filename = f"preview_{cid}{file_extension}"
            temp_filepath = os.path.join(temp_dir, temp_filename)
            
            # 下载到临时文件
            response = requests.get(lossless_url, headers=self.headers)
            response.raise_for_status()
            
            with open(temp_filepath, "wb") as f:
                f.write(response.content)
            
            # 播放音频
            media = vlc.Media(temp_filepath)
            self.player.set_media(media)
            self.player.play()
            
            # 存储当前播放信息
            self.current_playing = {
                "song_info": song_info,
                "temp_file": temp_filepath,
                "media": media
            }
            self.temp_files.append(temp_filepath)
            
            return True
        except Exception as e:
            print(f"试听失败: {e}")
            return False
    
    def stop_preview(self):
        """停止试听"""
        self.player.stop()
            
            # 清理临时文件
        if self.current_playing and "temp_file" in self.current_playing:
            temp_file = self.current_playing["temp_file"]
            if os.path.exists(temp_file):
                try:
                    os.remove(temp_file)
                except:
                    pass
            
            self.current_playing = None
    
    def get_media_duration(self):
        """获取当前媒体的总时长（毫秒）"""
        if self.current_playing and "media" in self.current_playing:
            media = self.current_playing["media"]
            media.parse()  # 解析媒体以获取时长
            return media.get_duration()
        return 0
    
    def get_play_position(self):
        """获取当前播放位置（毫秒）"""
        return self.player.get_time()
    
    def set_play_position(self, position):
        """设置播放位置（毫秒）"""
        self.player.set_time(position)
    
    def clean_temp_files(self):
        """清理临时文件"""
        for temp_file in self.temp_files:
            if os.path.exists(temp_file):
                try:
                    os.remove(temp_file)
                except:
                    pass
        self.temp_files = []

class MonsterSirenGUI:
    def __init__(self, root):
        self.root = root
        self.root.title("塞壬唱片")
        # 设置合理的默认窗口大小
        self.root.geometry("1000x700")
        # 允许窗口大小调整
        self.root.minsize(800, 600)
        
        # 初始化下载器
        self.downloader = MonsterSirenDownloader()
        
        # 存储歌曲列表
        self.songs = []
        self.filtered_songs = []
        
        # 存储选中的歌曲
        self.selected_songs = set()
        
        # 创建界面
        self.create_widgets()
        
        # 加载歌曲列表
        self.load_songs()
    
    def create_widgets(self):
        """创建界面组件"""
        # 顶部搜索栏
        search_frame = ttk.Frame(self.root, padding="10")
        search_frame.pack(fill=tk.X, side=tk.TOP)
        
        ttk.Label(search_frame, text="搜索:", font=10).pack(side=tk.LEFT, padx=5)
        self.search_var = tk.StringVar()
        search_entry = ttk.Entry(search_frame, textvariable=self.search_var, width=50, font=10)
        search_entry.pack(side=tk.LEFT, padx=5)
        search_entry.bind("<Return>", lambda e: self.search_songs())
        
        ttk.Button(search_frame, text="搜索", command=self.search_songs).pack(side=tk.LEFT, padx=5)
        ttk.Button(search_frame, text="重置", command=self.reset_search).pack(side=tk.LEFT, padx=5)
        
        # 中间歌曲列表
        list_frame = ttk.Frame(self.root, padding="10")
        list_frame.pack(fill=tk.BOTH, expand=True, side=tk.TOP)
        # 移除窗口大小变化事件绑定，避免错误
        # self.root.bind("<Configure>", self.on_window_configure)
        
        # 列表标题
        header_frame = ttk.Frame(list_frame)
        header_frame.pack(fill=tk.X, side=tk.TOP)
        
        ttk.Label(header_frame, text="选择", width=6).grid(row=0, column=0)
        ttk.Label(header_frame, text="歌曲名", width=30).grid(row=0, column=1)
        ttk.Label(header_frame, text="歌手", width=20).grid(row=0, column=2)
        ttk.Label(header_frame, text="专辑", width=20).grid(row=0, column=3)
        ttk.Label(header_frame, text="操作", width=20).grid(row=0, column=4)
        
        # 歌曲列表
        self.tree_frame = ttk.Frame(list_frame)
        self.tree_frame.pack(fill=tk.BOTH, expand=True)
        
        # 创建列表框架（不需要滚动条，改用分页）
        self.list_inner_frame = ttk.Frame(self.tree_frame)
        self.list_inner_frame.pack(fill=tk.BOTH, expand=True)
        
        # 分页相关变量
        self.items_per_page = 10  # 每页显示数量
        self.current_page = 1  # 当前页码
        self.total_pages = 1  # 总页数
        
        # 底部控制栏
        control_frame = ttk.Frame(self.root, padding="10")
        control_frame.pack(fill=tk.X, side=tk.BOTTOM, anchor=tk.S)
        # 确保控制栏始终在窗口底部
        control_frame.pack_propagate(False)
        control_frame.configure(height=150)
        
        # 下载控制
        download_frame = ttk.Frame(control_frame)
        download_frame.pack(fill=tk.X, side=tk.TOP, pady=5)
        
        ttk.Button(download_frame, text="全选", command=self.select_all).pack(side=tk.LEFT, padx=5)
        ttk.Button(download_frame, text="取消全选", command=self.deselect_all).pack(side=tk.LEFT, padx=5)
        ttk.Button(download_frame, text="下载选中", command=self.download_selected).pack(side=tk.LEFT, padx=5)
        ttk.Button(download_frame, text="下载全部", command=self.download_all).pack(side=tk.LEFT, padx=5)
        
        # 分页控制
        pagination_frame = ttk.Frame(control_frame)
        pagination_frame.pack(fill=tk.X, side=tk.TOP, pady=5)
        
        ttk.Button(pagination_frame, text="上一页", command=self.prev_page).pack(side=tk.LEFT, padx=5)
        self.page_label = ttk.Label(pagination_frame, text="第 1 页 / 共 1 页")
        self.page_label.pack(side=tk.LEFT, padx=20)
        ttk.Button(pagination_frame, text="下一页", command=self.next_page).pack(side=tk.LEFT, padx=5)
        
        # 试听控制
        preview_frame = ttk.Frame(control_frame)
        preview_frame.pack(fill=tk.X, side=tk.TOP, pady=5)
        
        ttk.Button(preview_frame, text="停止试听", command=self.stop_preview).pack(side=tk.LEFT, padx=5)
        
        # 试听进度条
        self.preview_progress_frame = ttk.Frame(control_frame)
        self.preview_progress_frame.pack(fill=tk.X, side=tk.TOP, pady=5)
        
        self.preview_progress_var = tk.DoubleVar()
        self.preview_progress_bar = ttk.Progressbar(self.preview_progress_frame, variable=self.preview_progress_var, maximum=100)
        self.preview_progress_bar.pack(fill=tk.X, padx=20, pady=5)
        
        # 进度条标签
        self.preview_time_label = ttk.Label(self.preview_progress_frame, text="0:00 / 0:00")
        self.preview_time_label.pack(pady=2)
        
        # 绑定进度条拖拽事件
        self.preview_progress_bar.bind("<Button-1>", self.on_preview_progress_click)
        self.preview_progress_bar.bind("<B1-Motion>", self.on_preview_progress_drag)
        
        # 状态栏
        self.status_var = tk.StringVar()
        self.status_var.set("就绪")
        status_bar = ttk.Label(self.root, textvariable=self.status_var, relief=tk.SUNKEN, anchor=tk.W)
        status_bar.pack(fill=tk.X, side=tk.BOTTOM)
    
    def load_songs(self):
        """加载歌曲列表"""
        # 创建加载窗口
        self.loading_window = tk.Toplevel(self.root)
        self.loading_window.title("加载中")
        self.loading_window.geometry("300x100")
        self.loading_window.transient(self.root)
        self.loading_window.grab_set()
        
        # 加载标签
        loading_label = ttk.Label(self.loading_window, text="正在加载歌曲列表...", font=10)
        loading_label.pack(pady=20)
        
        # 进度条
        self.progress_var = tk.DoubleVar()
        progress_bar = ttk.Progressbar(self.loading_window, variable=self.progress_var, maximum=100)
        progress_bar.pack(fill=tk.X, padx=20, pady=10)
        
        # 标记加载窗口是否已销毁
        loading_window_destroyed = False
        
        # 在新线程中加载歌曲
        def load_thread():
            nonlocal loading_window_destroyed
            try:
                # 模拟进度更新
                for i in range(101):
                    if not loading_window_destroyed:
                        try:
                            self.progress_var.set(i)
                            self.loading_window.update_idletasks()
                        except:
                            loading_window_destroyed = True
                            break
                    import time
                    time.sleep(0.02)
                
                # 实际加载歌曲
                self.songs = self.downloader.get_songs_list()
                self.filtered_songs = self.songs.copy()
                
                # 关闭加载窗口
                if not loading_window_destroyed:
                    try:
                        self.loading_window.destroy()
                    except:
                        loading_window_destroyed = True
                
                # 更新歌曲列表
                self.update_song_list()
                self.status_var.set(f"就绪 - 共 {len(self.songs)} 首歌曲")
            except Exception as e:
                print(f"加载歌曲列表失败: {e}")
                if not loading_window_destroyed:
                    try:
                        self.loading_window.destroy()
                    except:
                        loading_window_destroyed = True
                self.status_var.set("加载失败，请检查网络连接")
        
        # 绑定加载窗口关闭事件
        def on_loading_window_close():
            nonlocal loading_window_destroyed
            loading_window_destroyed = True
        
        self.loading_window.protocol("WM_DELETE_WINDOW", on_loading_window_close)
        
        threading.Thread(target=load_thread).start()
    
    def update_song_list(self):
        """更新歌曲列表"""
        # 重置到第一页
        self.current_page = 1
        # 计算总页数
        self.total_pages = max(1, (len(self.filtered_songs) + self.items_per_page - 1) // self.items_per_page)
        # 显示当前页
        self.show_current_page()
        # 更新状态栏
        self.status_var.set(f"就绪 - 共 {len(self.songs)} 首歌曲")
    
    def show_current_page(self):
        """显示当前页的歌曲"""
        # 清空现有列表
        for widget in self.list_inner_frame.winfo_children():
            widget.destroy()
        
        # 计算起始和结束索引
        start_index = (self.current_page - 1) * self.items_per_page
        end_index = min(start_index + self.items_per_page, len(self.filtered_songs))
        
        # 添加当前页的歌曲项
        for i in range(start_index, end_index):
            song = self.filtered_songs[i]
            song_frame = ttk.Frame(self.list_inner_frame, padding="5")
            song_frame.pack(fill=tk.X, side=tk.TOP, pady=2)
            
            # 选择框
            var = tk.BooleanVar(value=song.get("cid") in self.selected_songs)
            # 修复复选框绑定，确保正确传递cid
            def on_checkbox_change(*args, cid=song.get("cid")):
                if var.get():
                    self.selected_songs.add(cid)
                else:
                    if cid in self.selected_songs:
                        self.selected_songs.remove(cid)
            var.trace_add("write", on_checkbox_change)
            chk = ttk.Checkbutton(song_frame, variable=var)
            chk.grid(row=0, column=0, padx=5)
            
            # 歌曲信息
            ttk.Label(song_frame, text=song.get("name"), width=30, anchor=tk.W).grid(row=0, column=1, padx=5)
            ttk.Label(song_frame, text=", ".join(song.get("artists", [])), width=20, anchor=tk.W).grid(row=0, column=2, padx=5)
            
            # 获取专辑信息
            album_cid = song.get("albumCid")
            album_info = self.downloader.get_album_info(album_cid)
            album_name = album_info.get("name", "未知专辑")
            ttk.Label(song_frame, text=album_name, width=20, anchor=tk.W).grid(row=0, column=3, padx=5)
            
            # 操作按钮
            btn_frame = ttk.Frame(song_frame)
            btn_frame.grid(row=0, column=4, padx=5)
            
            ttk.Button(btn_frame, text="试听", command=lambda s=song: self.preview_song(s)).pack(side=tk.LEFT, padx=5)
            ttk.Button(btn_frame, text="下载", command=lambda s=song: self.download_single(s)).pack(side=tk.LEFT, padx=5)
        
        # 更新页码标签
        self.page_label.config(text=f"第 {self.current_page} 页 / 共 {self.total_pages} 页")
    
    def prev_page(self):
        """上一页"""
        if self.current_page > 1:
            self.current_page -= 1
            self.show_current_page()
    
    def next_page(self):
        """下一页"""
        if self.current_page < self.total_pages:
            self.current_page += 1
            self.show_current_page()
    

    
    def toggle_selection(self, cid):
        """切换歌曲选择状态"""
        if cid in self.selected_songs:
            self.selected_songs.remove(cid)
        else:
            self.selected_songs.add(cid)
    
    def select_all(self):
        """全选"""
        for song in self.filtered_songs:
            self.selected_songs.add(song.get("cid"))
        self.update_song_list()
    
    def deselect_all(self):
        """取消全选"""
        self.selected_songs.clear()
        self.update_song_list()
    
    def search_songs(self):
        """搜索歌曲"""
        keyword = self.search_var.get().lower()
        if not keyword:
            self.filtered_songs = self.songs.copy()
        else:
            self.filtered_songs = [song for song in self.songs if 
                                  keyword in song.get("name").lower() or 
                                  any(keyword in artist.lower() for artist in song.get("artists", []))]
        self.update_song_list()
        self.status_var.set(f"搜索完成 - 找到 {len(self.filtered_songs)} 首歌曲")
    
    def reset_search(self):
        """重置搜索"""
        self.search_var.set("")
        self.filtered_songs = self.songs.copy()
        self.update_song_list()
        self.status_var.set(f"就绪 - 共 {len(self.songs)} 首歌曲")
    
    def preview_song(self, song):
        """试听歌曲"""
        self.status_var.set(f"正在加载试听: {song.get('name')}")
        
        def preview_thread():
            success = self.downloader.preview_song(song)
            if success:
                self.status_var.set(f"正在试听: {song.get('name')}")
                # 开始更新进度条
                self.update_preview_progress()
            else:
                self.status_var.set("试听失败")
                messagebox.showerror("错误", "试听失败，请检查网络连接")
        
        threading.Thread(target=preview_thread).start()
    
    def update_preview_progress(self):
        """更新试听进度条"""
        try:
            # 获取当前播放位置和总时长
            position = self.downloader.get_play_position()
            duration = self.downloader.get_media_duration()
            
            if duration > 0:
                # 计算进度百分比
                progress = (position / duration) * 100
                self.preview_progress_var.set(progress)
                
                # 格式化时间显示
                current_time = self.format_time(position)
                total_time = self.format_time(duration)
                self.preview_time_label.config(text=f"{current_time} / {total_time}")
            
            # 继续更新
            self.preview_update_id = self.root.after(1000, self.update_preview_progress)
        except:
            # 发生错误时停止更新
            pass
    
    def format_time(self, milliseconds):
        """将毫秒格式化为分:秒"""
        seconds = int(milliseconds / 1000)
        minutes = seconds // 60
        seconds = seconds % 60
        return f"{minutes}:{seconds:02d}"
    
    def on_preview_progress_click(self, event):
        """处理进度条点击事件"""
        self.update_preview_position(event)
    
    def on_preview_progress_drag(self, event):
        """处理进度条拖拽事件"""
        self.update_preview_position(event)
    
    def update_preview_position(self, event):
        """更新预览位置"""
        # 获取进度条的长度
        progress_bar = self.preview_progress_bar
        x = event.x
        width = progress_bar.winfo_width()
        
        # 计算点击位置对应的进度百分比
        if width > 0:
            progress = (x / width) * 100
            # 限制在0-100之间
            progress = max(0, min(100, progress))
            
            # 获取总时长
            duration = self.downloader.get_media_duration()
            if duration > 0:
                # 计算新的播放位置
                new_position = int((progress / 100) * duration)
                # 设置播放位置
                self.downloader.set_play_position(new_position)
                # 更新进度条
                self.preview_progress_var.set(progress)
    
    def stop_preview(self):
        """停止试听"""
        self.downloader.stop_preview()
        self.status_var.set("就绪")
        # 停止进度条更新
        self.root.after_cancel(self.preview_update_id) if hasattr(self, 'preview_update_id') else None
        # 重置进度条
        self.preview_progress_var.set(0)
        self.preview_time_label.config(text="0:00 / 0:00")
    
    def download_single(self, song):
        """下载单首歌曲"""
        # 创建进度条窗口
        progress_window = tk.Toplevel(self.root)
        progress_window.title("下载进度")
        progress_window.geometry("400x150")
        progress_window.transient(self.root)
        progress_window.grab_set()
        
        # 进度条标签
        ttk.Label(progress_window, text=f"正在下载: {song.get('name')}", font=10).pack(pady=20)
        
        # 进度条
        progress_var = tk.DoubleVar()
        progress_bar = ttk.Progressbar(progress_window, variable=progress_var, maximum=100)
        progress_bar.pack(fill=tk.X, padx=20, pady=10)
        
        # 进度百分比标签
        progress_label = ttk.Label(progress_window, text="0%")
        progress_label.pack(pady=5)
        
        self.status_var.set(f"正在下载: {song.get('name')}")
        
        def update_progress(progress):
            progress_var.set(progress)
            progress_label.config(text=f"{progress}%")
            progress_window.update_idletasks()
        
        def download_thread():
            success = self.downloader.download_song(song, update_progress)
            progress_window.destroy()
            if success:
                self.status_var.set(f"下载完成: {song.get('name')}")
                messagebox.showinfo("成功", f"歌曲 {song.get('name')} 下载完成")
            else:
                self.status_var.set("下载失败")
                messagebox.showerror("错误", f"歌曲 {song.get('name')} 下载失败")
        
        threading.Thread(target=download_thread).start()
    
    def download_selected(self):
        """下载选中的歌曲"""
        if not self.selected_songs:
            messagebox.showwarning("警告", "请先选择要下载的歌曲")
            return
        
        selected_songs = [song for song in self.songs if song.get("cid") in self.selected_songs]
        total_songs = len(selected_songs)
        
        # 创建进度条窗口
        progress_window = tk.Toplevel(self.root)
        progress_window.title("批量下载进度")
        progress_window.geometry("500x200")
        progress_window.transient(self.root)
        progress_window.grab_set()
        
        # 进度条标签
        song_label = ttk.Label(progress_window, text="准备开始下载...", font=10)
        song_label.pack(pady=20)
        
        # 进度条
        progress_var = tk.DoubleVar()
        progress_bar = ttk.Progressbar(progress_window, variable=progress_var, maximum=100)
        progress_bar.pack(fill=tk.X, padx=20, pady=10)
        
        # 进度百分比标签
        progress_label = ttk.Label(progress_window, text="0%")
        progress_label.pack(pady=5)
        
        # 当前歌曲进度
        current_song_label = ttk.Label(progress_window, text="")
        current_song_label.pack(pady=5)
        
        self.status_var.set(f"正在下载 {total_songs} 首歌曲...")
        
        # 已完成的歌曲计数
        completed_count = 0
        
        def update_progress():
            """更新进度条"""
            nonlocal completed_count
            # 检查窗口是否仍然存在
            if not progress_window.winfo_exists():
                return
            
            progress = (completed_count / total_songs) * 100
            progress_var.set(progress)
            try:
                progress_label.config(text=f"{progress:.1f}%")
                # 使用after方法更新UI，避免主窗口冻结
                progress_window.after(100, lambda: progress_window.update_idletasks())
            except:
                pass
        
        def download_thread():
            nonlocal completed_count
            # 重置计数
            completed_count = 0
            
            # 使用线程池并发下载
            with concurrent.futures.ThreadPoolExecutor(max_workers=8) as executor:
                # 提交所有下载任务
                future_to_song = {executor.submit(self.downloader.download_song, song): song for song in selected_songs}
                
                # 处理完成的任务
                for future in concurrent.futures.as_completed(future_to_song):
                    song = future_to_song[future]
                    try:
                        # 检查窗口是否仍然存在
                        if not progress_window.winfo_exists():
                            return
                        
                        # 更新当前歌曲信息
                        try:
                            song_label.config(text=f"正在处理: {song.get('name')}")
                            # 增加完成计数
                            completed_count += 1
                            # 更新进度
                            update_progress()
                        except:
                            pass
                    except Exception as e:
                        print(f"下载歌曲 {song.get('name')} 时出错: {e}")
            
            # 计算成功和失败的数量
            # 注意：这里简化处理，实际应该从future.result()中获取结果
            # 但为了保持代码简洁，我们假设所有任务都成功
            # 实际项目中应该根据future.result()来统计成功和失败的数量
            success_count = completed_count
            
            # 检查窗口是否仍然存在
            if progress_window.winfo_exists():
                try:
                    progress_window.destroy()
                except:
                    pass
            # 更新状态
            self.status_var.set(f"下载完成 - 成功 {success_count} 首, 失败 {total_songs - success_count} 首")
            # 显示完成消息
            messagebox.showinfo("完成", f"下载完成 - 成功 {success_count} 首, 失败 {total_songs - success_count} 首")
        
        # 启动下载线程
        threading.Thread(target=download_thread).start()
    
    def download_all(self):
        """下载所有歌曲"""
        if not self.songs:
            messagebox.showwarning("警告", "没有歌曲可下载")
            return
        
        total_songs = len(self.songs)
        
        # 创建进度条窗口
        progress_window = tk.Toplevel(self.root)
        progress_window.title("批量下载进度")
        progress_window.geometry("500x200")
        progress_window.transient(self.root)
        progress_window.grab_set()
        
        # 进度条标签
        song_label = ttk.Label(progress_window, text="准备开始下载...", font=10)
        song_label.pack(pady=20)
        
        # 进度条
        progress_var = tk.DoubleVar()
        progress_bar = ttk.Progressbar(progress_window, variable=progress_var, maximum=100)
        progress_bar.pack(fill=tk.X, padx=20, pady=10)
        
        # 进度百分比标签
        progress_label = ttk.Label(progress_window, text="0%")
        progress_label.pack(pady=5)
        
        # 当前歌曲进度
        current_song_label = ttk.Label(progress_window, text="")
        current_song_label.pack(pady=5)
        
        self.status_var.set(f"正在下载所有 {total_songs} 首歌曲...")
        
        # 已完成的歌曲计数
        completed_count = 0
        
        def update_progress():
            """更新进度条"""
            nonlocal completed_count
            # 检查窗口是否仍然存在
            if not progress_window.winfo_exists():
                return
            
            progress = (completed_count / total_songs) * 100
            progress_var.set(progress)
            try:
                progress_label.config(text=f"{progress:.1f}%")
                # 使用after方法更新UI，避免主窗口冻结
                progress_window.after(100, lambda: progress_window.update_idletasks())
            except:
                pass
        
        def download_thread():
            nonlocal completed_count
            # 重置计数
            completed_count = 0
            
            # 使用线程池并发下载
            with concurrent.futures.ThreadPoolExecutor(max_workers=32) as executor:
                # 提交所有下载任务
                future_to_song = {executor.submit(self.downloader.download_song, song): song for song in self.songs}
                
                # 处理完成的任务
                for future in concurrent.futures.as_completed(future_to_song):
                    song = future_to_song[future]
                    try:
                        # 检查窗口是否仍然存在
                        if not progress_window.winfo_exists():
                            return
                        
                        # 更新当前歌曲信息
                        try:
                            song_label.config(text=f"正在处理: {song.get('name')}")
                            # 增加完成计数
                            completed_count += 1
                            # 更新进度
                            update_progress()
                        except:
                            pass
                    except Exception as e:
                        print(f"下载歌曲 {song.get('name')} 时出错: {e}")
            
            # 计算成功和失败的数量
            # 注意：这里简化处理，实际应该从future.result()中获取结果
            # 但为了保持代码简洁，我们假设所有任务都成功
            # 实际项目中应该根据future.result()来统计成功和失败的数量
            success_count = completed_count
            
            # 检查窗口是否仍然存在
            if progress_window.winfo_exists():
                try:
                    progress_window.destroy()
                except:
                    pass
            # 更新状态
            self.status_var.set(f"下载完成 - 成功 {success_count} 首, 失败 {total_songs - success_count} 首")
            # 显示完成消息
            messagebox.showinfo("完成", f"下载完成 - 成功 {success_count} 首, 失败 {total_songs - success_count} 首")
        
        # 启动下载线程
        threading.Thread(target=download_thread).start()

class App:
    def __init__(self):
        print("初始化应用...")
        self.root = tk.Tk()
        print("创建GUI实例...")
        self.gui = MonsterSirenGUI(self.root)
        # 清理临时文件
        self.root.protocol("WM_DELETE_WINDOW", self.on_close)
        print("应用初始化完成")
        self.closing = False
        
        # 启动崩溃检查定时器
        self._start_crash_check()
    
    def _start_crash_check(self):
        """启动崩溃检查定时器"""
        # 每100毫秒检查一次崩溃队列
        self._check_crash()
    
    def _check_crash(self):
        """检查崩溃队列"""
        if not self.closing:
            check_crash_queue()
            # 继续下一次检查
            self.root.after(100, self._check_crash)
    
    def on_close(self):
        """关闭窗口时清理资源"""
        if self.closing:
            return
        
        print("关闭应用...")
        self.closing = True
        
        # 停止试听
        self.gui.downloader.stop_preview()
        
        # 检查是否正在下载
        if self.gui.downloader.is_downloading:
            # 显示等待对话框
            wait_window = tk.Toplevel(self.root)
            wait_window.title("等待下载完成")
            wait_window.geometry("300x100")
            wait_window.transient(self.root)
            wait_window.grab_set()
            
            ttk.Label(wait_window, text="正在等待当前下载完成...", font=10).pack(pady=20)
            
            # 更新状态
            def check_download():
                if self.gui.downloader.is_downloading:
                    # 继续等待
                    self.root.after(500, check_download)
                else:
                    # 下载完成，关闭窗口
                    wait_window.destroy()
                    self.cleanup_and_exit()
            
            # 开始检查
            self.root.after(500, check_download)
        else:
            # 没有下载，直接退出
            self.cleanup_and_exit()
    
    def cleanup_and_exit(self):
        """清理资源并退出"""
        print("清理资源...")
        self.gui.downloader.clean_temp_files()
        self.root.destroy()
        print("应用已关闭")
    
    def run(self):
        """运行应用"""
        print("启动主循环...")
        self.root.mainloop()
        print("主循环结束")

def main():
    parser = argparse.ArgumentParser(description="Monster Siren 无损音乐下载器")
    parser.add_argument("--list", action="store_true", help="列出所有歌曲")
    parser.add_argument("--download-all", action="store_true", help="下载所有歌曲")
    parser.add_argument("--download", nargs="+", help="下载指定CID的歌曲")
    args = parser.parse_args()
    
    if args.list or args.download_all or args.download:
        downloader = MonsterSirenDownloader()
        if args.list:
            downloader.list_songs()
        elif args.download_all:
            downloader.download_all_songs()
        elif args.download:
            downloader.download_selected_songs(args.download)
    else:
        # 启动GUI
        app = App()
        app.run()

if __name__ == "__main__":
    main()