#pragma once

#include "weave.hpp"

#include <taglib/tag.h>
#include <taglib/fileref.h>
#include <taglib/tpropertymap.h>

#include <unordered_set>

#include <ghc/filesystem.hpp>
#include <atomic>
#include <set>
#include <ranges>
#include <functional>

using namespace weave;

struct TrackPlayer : weave::audio_renderer<TrackPlayer>
{
  void render_audio(weave::audio_output_stream& os) {
    int h = head;
    if (h < 0) {
      std::ranges::fill(os, 0.f);
      return;
    }
    const float gain = volume.load(std::memory_order_relaxed);
    auto n = std::min<std::ptrdiff_t>(os.num_samples(), (std::ptrdiff_t)buffer.size() - h);
    auto src = buffer.begin() + h;

    auto out = std::transform(src, src + n, os.begin(),
                              [gain] (float s) { return s * gain; });
    std::fill(out, os.end(), 0.f);

    if (h + n >= (std::ptrdiff_t)buffer.size()) {
      head = -1;
      done_reading = true;
      if (on_done_reading) 
        on_done_reading();
    }
    else
      head = h + n;
}
  
  ~TrackPlayer(){
    head = -1;
  }
  
  std::atomic<float> volume = 1.f;
  weave::audio_buffer buffer;
  std::atomic<int> head = -1;
  std::atomic<bool> done_reading = false;
  std::function<void()> on_done_reading;
};

static optional<weave::image<weave::rgba<unsigned char>>> read_file_cover(const std::string& path) {
  TagLib::FileRef f{path.c_str()};
  if (!f.tag())
    return {};
  auto pic_infos = f.complexProperties("PICTURE");
  if (pic_infos.begin() == pic_infos.end())
    return {};
  auto& pic = *pic_infos.begin();
  auto data_it = pic.find("data");
  if (data_it == pic.end())
    return {};
  auto&& data_vec = data_it->second.toByteVector();
  return weave::decode_image({(unsigned char*)data_vec.data(), data_vec.size()});
}

struct Album {
    
  // Name and artist
  using Key = weave::tuple<std::string_view, std::string_view>;
  
  bool less(Key o) const {
    auto [artist_name2, name2] = o;
    if (artist < artist_name2)
      return true;
    if (artist_name2 < artist)
      return false;
    return name < name2;
  }
  
  bool operator<(const Album& o) const {  
    return less({o.artist, o.name});
  }
  
  bool operator<(const tuple<std::string_view, std::string_view>& o) const {
    return less(o);
  }
  
  bool operator>(const tuple<std::string_view, std::string_view>& o) const {
    return !less(o) && !(*this == o);
  }
  
  bool operator==(const Album& o) const {
    return name == o.name && artist == o.artist;
  }
  
  bool operator==(Key k) const {
    return artist == get<0>(k) && name == get<1>(k);
  }
  
  bool operator!=(auto& o) const { return not ((*this) == o); }
  
  std::string_view title() const { return name; }
  
  std::string artist;
  std::string name;
  mutable observed_value<weave::image<weave::rgb_u8>> cover;
  mutable std::vector<int> tracks;
};
  
inline bool operator<(const tuple<std::string_view, std::string_view> s, const Album& a) {
  auto [artist, title] = s;
  if (artist < a.artist)
    return true;
  if (artist > a.artist)
    return false;
  return title < a.name;
}

struct Artist {
    
  bool operator<(std::string_view str) const { 
    return name < str;
  }
  
  bool operator==(std::string_view str) const {
    return name == str;
  }
  
  auto operator<=>(const Artist& artist) const {
    return name <=> artist.name;
  }
  
  std::string name;
  mutable std::unordered_set<std::string> albums; 
};

bool operator<(std::string_view str, const Artist& a) {
  return str < a.name;
}
  
struct Database {
  
  using Self = Database;
  Database() = default;
  Database(const Database&) = delete;
  
  using Album = Album; 
  using Artist = Artist; 
  
  struct Track {
    
    auto& title(this auto& self) { return self.properties[0]; }
    auto& artist(this auto& self) { return self.properties[1]; }
    auto& album(this auto& self) { return self.properties[2]; }
    auto& date_added(this auto& self) { return self.properties[3]; }
    
    std::string file_path;
    std::string properties[4];
  };
  
  struct Playlist {
    std::string name;
    std::vector<int> tracks;
  };
  
  static constexpr std::string properties_v[] = {
    "Title", "Artist", "Album", "Date added"
  };
  
  std::size_t track_count = 0;
  observed_value<std::unordered_map<std::size_t, Track>> tracks;
  std::set<Artist, std::less<>> artists; // We want artists ordered by default
  std::vector<Playlist> playlists_v;
  std::set<Album, std::less<>> albums;
  
  template <class T>
  void delete_tracks(T&& range) {
    tracks.mut();
    for (auto i : range) {
      tracks->erase(i);
    }
  }
  
  bool add_track_from_file(const std::string& path) {
    TagLib::FileRef f{path.c_str()};
    if (!f.tag())
      return false;
    auto tag = f.tag();
    auto Title = tag->title().to8Bit();
    auto Artist = tag->artist().to8Bit();
    auto Album = tag->album().to8Bit();
    if (Title == "")
      Title = ghc::filesystem::path(path).stem();
    auto Now = std::chrono::system_clock::now();
    auto DateAdded = std::format("{} {:%R}", 
      std::chrono::year_month_day(std::chrono::floor<std::chrono::days>(Now)), 
      Now);
    auto tid = track_count++;
    auto [it, inserted] = tracks.mut().emplace(tid, Track{path, {Title, Artist, Album, DateAdded}});
    try_add_artist(Artist);
    try_add_album(it->second, tid);
    return true;
  }
  
  void set_artist_name(int track_id, std::string_view str) {
    auto& t = tracks.mut()[track_id];
    t.artist() = str;
    TagLib::FileRef file{t.file_path.c_str()};
    file.tag()->setArtist(std::string{str});
    file.save();
  }
  
  void set_track_title(int track_id, std::string_view str) {
    auto& t = tracks.mut()[track_id];
    t.title() = str;
    TagLib::FileRef file{t.file_path.c_str()};
    file.tag()->setTitle(std::string{str});
    file.save();
  }
  
  void set_album_name(int track_id, std::string_view str) {
    auto& t = tracks.mut()[track_id];
    t.album() = str;
    TagLib::FileRef file{t.file_path.c_str()};
    file.tag()->setAlbum(std::string{str});
    file.save();
  }
  
  bool empty() const { return tracks->empty(); }
  auto num_tracks() const { return tracks->size(); }
  
  auto& track(this auto& self, std::size_t id) { return self.tracks->find(id)->second; }
  
  auto& playlists() const { 
    return playlists_v;
  }
  
  void add_playlist() {
    playlists_v.push_back({"Playlist1"});
  }
  
  auto& playlist(int id) {
    return playlists()[id];
  }
  
  auto& album(std::string_view artist, std::string_view title) {
    auto it = albums.find(tuple{artist, title});
    assert( it != albums.end() && "album not found?" );
    return *it;
  }
  
  auto artist_albums(std::string_view artist) {
    auto it = artists.find(artist);
    assert( it != artists.end() && "artist not found?" );
    return std::views::transform(it->albums, 
                                [artist = std::string_view{it->name}, this] (auto& album) -> auto& {
                                  auto it = albums.find(tuple{artist, std::string_view{album}});
                                  assert( it != albums.end() && "album not found?" );
                                  return *it;
                                });
  }
  
  auto album_tracks(const Album& a) const {
    return std::views::transform( a.tracks, 
                                 [this] (int id) -> auto { return tuple<const Database::Track&, int>{track(id), id}; });
  }
  
  auto album_tracks(std::string_view artist, std::string_view title) {
    return album_tracks(album(artist, title));
  }
  
  auto playlist_tracks(int playlist_id) const {
    return std::views::transform( playlists_v[playlist_id].tracks, 
                                  [this] (int id) -> auto { return tuple<const Database::Track&, int>{track(id), id}; } );
  }
  
  void add_to_playlist(int playlist_id, int track_id) {
    playlists_v[playlist_id].tracks.push_back(track_id);
  }
  
  private : 
  
  void try_add_artist(const std::string& str) {
    if (str == "")
      return;
    auto it = artists.find(std::string_view{str});
    if (it == artists.end())
      artists.insert(it, Artist{str});
  }
  
  void try_add_album(Track& track, std::size_t track_id) {
    auto key = weave::tuple{std::string_view{track.artist()}, std::string_view{track.album()}};
    auto it = albums.find(key);
    if (it == albums.end() || *it != key) {
      bool whatever;
      std::tie(it, whatever) = albums.insert(Album{std::string(get<0>(key)), std::string(get<1>(key))});
    }
    if (it->cover->empty()) {
      auto c = read_file_cover(track.file_path);
      if (c)
        it->cover = c->to<weave::rgb_u8>();
    }
    it->tracks.push_back(track_id);
    
    auto artist_key = std::string_view{track.artist()};
    auto ait = artists.find(artist_key);
    if (ait == artists.end()) {
      auto [it2, inserted] = artists.insert(Artist{track.artist()});
      it2->albums.insert(track.album());
    }
    else
      ait->albums.insert(track.album());
  }
};

template <>
struct weave::table_model<std::unordered_map<std::size_t, Database::Track>> {
  auto&& properties(ignore) { return Database::properties_v; }
  auto& cells(auto& self) { return self; }
  bool property_is_editable(unsigned index) {
    if (index == 3)
      return false;
    return true;
  }
  auto& cell_properties(const Database::Track& t) { return t.properties; }
};

namespace fs = ghc::filesystem; 

inline bool is_audio_file(fs::path path) {
  auto ext = path.extension().string();
  return ext == ".wav" || ext == ".WAV" || ext == ".mp3" || ext == ".aiff" || ext == ".aif"
        || ext == ".flac" || ext == ".FLAC";
}

struct State : weave::app_state {
  
  void set_playlist_name(int id, std::string_view str) {
    database.playlists_v[id].name = str;
  }
  
  template <class IdRange>
  void set_artist_name(IdRange ids, std::string_view str) {
    for (auto i : ids)
      database.set_artist_name(i, str);
  }
  
  template <class IdRange>
  void set_tracks_title(IdRange ids, std::string_view str) {
    for (auto i : ids)
      database.set_track_title(i, str);
  }
  
  template <class IdRange>
  void set_album_name(IdRange ids, std::string_view str) {
    for (auto i : ids)
      database.set_album_name(i, str);
  }
  
  bool is_playing() const {
    return is_playing_v;
  }
  
  float current_track_position() const {
    return (float)player.head / player.buffer.size();
  }
  
  void set_track_position(float ratio) {
    player.head = ratio * player.buffer.size();
  }
  
  bool set_play(bool Play) {
    if (Play)
      play();
    else
      pause();
    return is_playing();
  }
  
  void play() {
    if (database.empty())
      return;
    if (!current_track_id) {
      current_track_id = 0;
    }
    if (is_playing())
      pause();
    if (buffer_track_id != current_track_id)
    {
      auto id = *current_track_id;
      auto& path = database.track(id).file_path;
      auto buf = read_audio_file(path);
      if (!buf)
        return;
      player.buffer = *buf;
      player.head = 0;
      buffer_track_id = *current_track_id;
      auto cover = read_file_cover(path);
      if (cover) {
        current_cover.mut() = std::move(*cover);
      }
      player.done_reading = false;
    }
    else if (player.head < 0)
    {
      // same track as the one in the buffer, but it already played to the end: rewind it
      player.head = 0;
      player.done_reading = false;
    }
    
    player.start_audio_render();
    is_playing_v = true;
  }
  
  void pause() {
    player.stop_audio_render();
    is_playing_v = false;
  }
  
  template <class T> 
  void queue_tracks(T&& range) {
    tracks_queue = range | std::ranges::to<std::vector<std::size_t>>();
  }
  
  void next_track() {
    if (tracks_queue.size()) {
      current_track_id = tracks_queue.back();
      tracks_queue.pop_back();
      play();
    }
    else 
      current_track_id = std::nullopt;
  }
  
  void previous_track() {
    if (current_track_id && *current_track_id != 0)
      play_track(*current_track_id - 1);
  }
  
  void play_track(int id) {
    current_track_id = id;
    play();
  }
  
  void load_track(const std::string& path) {  
    database.add_track_from_file(path);
  }
  
  auto& track(this auto& self, int id) {
    return self.database.track(id);
  }
  
  const Database::Track* current_track() const {
    if (current_track_id)
      return &database.track(*current_track_id);
    return nullptr;
  }
  
  std::string_view current_track_name() {
    if (current_track())
      return current_track()->title();
    return "No track playing";
  }
  
  void check_done_reading() {
    if (player.done_reading.exchange(false)) {
      next_track();
    }
  }
  
  // in seconds
  int current_track_length() const {
    return player.buffer.size() / (player.buffer.num_channels * player.samplerate());
  }
  
  auto& artists() { return database.artists; }
  auto& songs() { return database.tracks; }
  auto& playlists() const { return database.playlists(); }
  
  void load_directory(ghc::filesystem::path p) {
    for (auto&& f : fs::recursive_directory_iterator(p))
      if (!is_directory(f) && is_audio_file(f.path()))
        load_track(f.path().string());
  }
  
  void add_playlist() { database.add_playlist(); }
  
  void add_to_playlist(int playlist_id, int track_id) {
    database.add_to_playlist(playlist_id, track_id);
  }
  
  template <class T> 
  void delete_tracks(T&& tracks) {
    if (!current_track_id)
      database.delete_tracks(tracks);
    else
      for (auto i : tracks)
        if (*current_track_id == i) {
          pause();
          current_track_id.reset();
        }
  }
  std::vector<std::size_t> tracks_queue;
  TrackPlayer player;
  std::optional<int> current_track_id;
  int buffer_track_id = -1;
  bool is_playing_v = false;
  
  Database database;
  observed_value<weave::image<rgba<unsigned char>>> current_cover;
};