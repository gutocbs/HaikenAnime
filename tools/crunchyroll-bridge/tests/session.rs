use crunchyroll_bridge::protocol::ErrorCode;
use crunchyroll_bridge::session::answered;
use tokio::runtime::Runtime;

#[test]
fn a_panic_in_the_library_becomes_an_answer() {
    let result = Runtime::new().unwrap().block_on(answered(async {
        let missing: Option<u32> = std::hint::black_box(None);
        Ok(missing.unwrap())
    }));

    assert_eq!(result, Err(ErrorCode::InvalidResponse));
}
