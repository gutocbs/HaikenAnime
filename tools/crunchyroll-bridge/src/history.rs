//! Watch history as the application sees it. Numbers and titles stay as Crunchyroll sent them.

use crate::protocol::ErrorCode;
use crunchyroll_rs::MediaCollection;
use crunchyroll_rs::list::WatchHistoryEntry;
use serde::Serialize;

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Serialize)]
#[serde(rename_all = "snake_case")]
pub enum Kind {
    Episode,
    Movie,
    #[default]
    Unknown,
}

#[derive(Clone, Debug, Default, PartialEq, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct HistoryItem {
    pub content_id: String,
    pub kind: Kind,
    pub series_title: String,
    pub season_title: String,
    pub title: String,
    pub season_number: Option<u32>,
    pub episode_number: Option<u32>,
    pub display_number: String,
    pub sequence_number: Option<f32>,
    pub duration_seconds: Option<i64>,
    pub playhead_seconds: u32,
    pub fully_watched: bool,
    pub date_played: String,
}

/// The library fills absent fields with defaults, so a changed format must be detected here instead of
/// looking like an empty or very old history.
pub fn convert(entries: &[WatchHistoryEntry]) -> Result<Vec<HistoryItem>, ErrorCode> {
    entries.iter().map(item).collect()
}

fn item(entry: &WatchHistoryEntry) -> Result<HistoryItem, ErrorCode> {
    if entry.id.is_empty() || entry.date_played.as_second() == 0 {
        return Err(ErrorCode::InvalidResponse);
    }
    let details = match &entry.panel {
        Some(MediaCollection::Episode(episode)) => HistoryItem {
            kind: Kind::Episode,
            series_title: episode.series_title.clone(),
            season_title: episode.season_title.clone(),
            title: episode.title.clone(),
            // Zero is kept: it marks specials, whose numbers are not episodes of the series.
            season_number: Some(episode.season_number),
            episode_number: episode.episode_number,
            display_number: episode.episode.clone(),
            sequence_number: Some(episode.sequence_number),
            duration_seconds: Some(episode.duration.as_secs()).filter(|seconds| *seconds > 0),
            ..Default::default()
        },
        Some(MediaCollection::Movie(movie)) => HistoryItem {
            kind: Kind::Movie,
            series_title: movie.movie_listing_title.clone(),
            title: movie.title.clone(),
            duration_seconds: Some(movie.duration.as_secs()).filter(|seconds| *seconds > 0),
            ..Default::default()
        },
        _ => HistoryItem::default(),
    };
    Ok(HistoryItem {
        content_id: entry.id.clone(),
        playhead_seconds: entry.playhead,
        fully_watched: entry.fully_watched,
        date_played: entry.date_played.to_string(),
        ..details
    })
}
