use crunchyroll_bridge::history::{Kind, convert};
use crunchyroll_bridge::protocol::ErrorCode;
use crunchyroll_rs::list::WatchHistoryEntry;
use serde_json::{Value, json};

fn fixture() -> Value {
    serde_json::from_str(include_str!("fixtures/watch-history.json")).unwrap()
}

fn entries(value: Value) -> Vec<WatchHistoryEntry> {
    serde_json::from_value(value).unwrap()
}

#[test]
fn episode_keeps_original_titles_numbers_and_playhead() {
    let items = convert(&entries(fixture())).unwrap();

    assert_eq!(items.len(), 5);
    assert_eq!(items[0].kind, Kind::Episode);
    assert_eq!(items[0].series_title, "例のアニメ");
    assert_eq!(items[0].title, "その日");
    assert_eq!((items[0].season_number, items[0].episode_number), (Some(1), Some(2)));
    assert_eq!((items[0].playhead_seconds, items[0].duration_seconds), (730, Some(1420)));
    assert!(items[4].fully_watched);
}

#[test]
fn season_zero_is_sent_because_it_marks_specials() {
    let mut value = fixture();
    value[0]["panel"]["episode_metadata"]["season_number"] = json!(0);

    let items = convert(&entries(value)).unwrap();

    assert_eq!((items[0].season_number, items[0].episode_number), (Some(0), Some(2)));
}

#[test]
fn special_keeps_its_number_without_becoming_an_integer() {
    let items = convert(&entries(fixture())).unwrap();

    assert_eq!(items[1].kind, Kind::Episode);
    assert_eq!((items[1].episode_number, items[1].display_number.as_str()), (None, "13.5"));
    assert_eq!(items[1].sequence_number, Some(13.5));
}

#[test]
fn movie_uses_its_listing_as_series_title() {
    let items = convert(&entries(fixture())).unwrap();

    assert_eq!((items[2].kind, items[2].series_title.as_str()), (Kind::Movie, "Example Movie"));
    assert_eq!(items[2].episode_number, None);
}

#[test]
fn entry_without_details_is_unknown() {
    let items = convert(&entries(fixture())).unwrap();

    assert_eq!(items[3].kind, Kind::Unknown);
    assert_eq!(items[3].content_id, "REMOVED1");
}

#[test]
fn missing_required_fields_reject_the_whole_response() {
    for field in ["id", "date_played"] {
        let mut value = fixture();
        value[4].as_object_mut().unwrap().remove(field);
        assert_eq!(convert(&entries(value)).unwrap_err(), ErrorCode::InvalidResponse, "{field}");
    }
}

#[test]
fn item_is_serialized_with_the_protocol_names() {
    let items = convert(&entries(fixture())).unwrap();

    assert_eq!(
        serde_json::to_value(&items[1]).unwrap(),
        json!({
            "contentId": "SPECIAL1", "kind": "episode", "seriesTitle": "Example Show", "seasonTitle": "Season 1",
            "title": "Recap", "seasonNumber": 1, "episodeNumber": null, "displayNumber": "13.5",
            "sequenceNumber": 13.5, "durationSeconds": 1420, "playheadSeconds": 60, "fullyWatched": false,
            "datePlayed": "2026-12-24T20:00:00Z"
        })
    );
}
