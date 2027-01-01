//! tools/content/eashl-pro.json: every option, attribute and boost of My Pro as the game has them, and the bytes they are.

use std::collections::BTreeMap;
use std::sync::LazyLock;

use serde::Deserialize;
use serde_json::{json, Value as Json};

const DATA: &str = include_str!("../../../../../../../tools/content/eashl-pro.json");
/// Forwards, then defensemen: six categories each (documentation/game/skater-overalls.md).
const SKATER_OVERALL: &str = include_str!("../../../../../../../tools/content/skater-overall.csv");

#[derive(Deserialize)]
pub struct Position {
    /// The record's place in the profile.
    pub slot: usize,
    /// "F", "D" or "G".
    pub types: String,
}

#[derive(Deserialize)]
pub struct Type {
    #[serde(rename = "for")]
    pub group: String,
    pub v: u8,
    pub cap: Vec<i32>,
    /// By attribute: the XP of each point above the start.
    pub cost: BTreeMap<usize, Vec<i32>>,
}

#[derive(Deserialize)]
pub struct Category {
    pub attributes: Vec<(usize, String)>,
}

#[derive(Deserialize)]
pub struct Attributes {
    pub skater: Vec<Category>,
    pub goalie: Vec<Category>,
}

/// Three items: `id`, `id` + 1 and `id` + 2 for +3, +5 and +7.
#[derive(Deserialize)]
pub struct Boost {
    pub id: i32,
    pub attr: usize,
    pub fits: usize,
}

/// A whole set of ratings that is played with instead of the build's own.
#[derive(Deserialize)]
pub struct Pack {
    pub id: i32,
    #[serde(rename = "for")]
    pub group: String,
    /// By attribute; 0 leaves the build's own.
    pub ratings: Vec<i32>,
}

#[derive(Deserialize)]
pub struct Slot {
    #[serde(rename = "type")]
    pub kind: usize,
    /// Takes every item of its kind of player.
    pub any: u8,
    #[serde(rename = "for")]
    pub who: String,
}

#[derive(Deserialize)]
pub struct Choice {
    pub v: Vec<u8>,
    #[serde(default)]
    pub when: BTreeMap<String, String>,
    #[serde(default)]
    pub no_visor: bool,
}

#[derive(Deserialize)]
#[serde(untagged)]
pub enum Opt {
    Choice(Choice),
    Word(String),
}

#[derive(Deserialize)]
pub struct Setting {
    pub id: String,
    pub name: String,
    pub kind: String,
    #[serde(rename = "for", default)]
    pub who: String,
    /// One for every build of the player.
    #[serde(default)]
    pub shared: bool,
    pub at: Vec<usize>,
    #[serde(default)]
    pub options: Vec<Opt>,
    #[serde(default)]
    pub min: i64,
    #[serde(default)]
    pub max: i64,
    #[serde(default)]
    pub size: usize,
    #[serde(default)]
    pub most: usize,
    #[serde(default)]
    pub zones: Vec<String>,
}

impl Setting {
    pub fn choices(&self) -> impl Iterator<Item = &Choice> {
        self.options.iter().filter_map(|o| match o { Opt::Choice(c) => Some(c), Opt::Word(_) => None })
    }

    /// The bytes of the record it has.
    pub fn bytes(&self) -> Vec<usize> {
        match self.kind.as_str() {
            "text" => (self.at[0]..self.at[0] + self.size).collect(),
            "colors" => (self.at[0]..self.at[0] + 3 * self.zones.len()).collect(),
            _ => self.at.clone(),
        }
    }
}

#[derive(Deserialize)]
pub struct Catalog {
    /// Each category's.
    pub xp: i32,
    pub start: i32,
    pub positions: Vec<Position>,
    pub types: Vec<Type>,
    pub attributes: Attributes,
    pub goalie_overall: Vec<Vec<i32>>,
    pub boost_slots: Vec<Slot>,
    pub boosts: Vec<Boost>,
    pub packs: Vec<Pack>,
    /// What a boost's three items add: `id`, `id + 1`, `id + 2`.
    pub boost_amounts: Vec<i32>,
    pub settings: Vec<Setting>,
}

impl Catalog {
    pub fn position(&self, slot: usize) -> Option<&Position> {
        self.positions.iter().find(|p| p.slot == slot)
    }

    pub fn setting(&self, id: &str) -> Option<&Setting> {
        self.settings.iter().find(|s| s.id == id)
    }
}

pub static CATALOG: LazyLock<Catalog> = LazyLock::new(|| serde_json::from_str(DATA).expect("tools/content/eashl-pro.json"));

fn rows(csv: &str) -> Vec<Vec<i32>> {
    csv.lines().map(|l| l.split(',').map(|n| n.trim().parse().expect("skater weight")).collect()).collect()
}

/// By position type: rows of low, high, share, then (attribute, weight) pairs.
pub static OVERALL: LazyLock<BTreeMap<&'static str, Vec<Vec<i32>>>> = LazyLock::new(|| {
    let mut f = rows(SKATER_OVERALL);
    let d = f.split_off(6);
    BTreeMap::from([("F", f), ("D", d), ("G", CATALOG.goalie_overall.clone())])
});

/// What the pages build themselves from.
pub static PAGE: LazyLock<Json> = LazyLock::new(|| {
    let mut j: Json = serde_json::from_str(DATA).expect("tools/content/eashl-pro.json");
    j["overall"] = json!(*OVERALL);
    j
});
