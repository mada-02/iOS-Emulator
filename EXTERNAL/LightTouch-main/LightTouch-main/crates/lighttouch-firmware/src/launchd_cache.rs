//! launchd's job cache. From iOS 8 on launchd doesn't read /System/Library/LaunchDaemons: it takes every job from a
//! binary property list built with the firmware, a section of xpcd_cache.dylib, itself inside the dyld shared cache.
//! So a job this tool edits, adds or disables in the folder changes nothing until that list says the same.
use crate::error::Result;
use crate::hfs::Editor;
use crate::macho::{c_bytes, le32, LC_SEGMENT};
use crate::plistedit::{self, dict, Format};
use crate::shared_cache::DyldSharedCache;
use crate::system_edits::DAEMONS;
use plist::{Dictionary, Value};
use std::ops::Range;

const IMAGE: &str = "/System/Library/Caches/com.apple.xpcd/xpcd_cache.dylib";
const SECTION: &[u8] = b"__xpcd_cache";
const JOBS: &str = "LaunchDaemons";
/// The start of the names of the jetsam properties, launchd's per-board limits for each job.
const LIMITS: &str = "com.apple.jetsamproperties.";

/// Makes the job cache in the shared cache at `cache` agree with the volume's LaunchDaemons folder: edited jobs
/// replaced, new ones added, disabled and removed ones left out. Does nothing before iOS 8, which has no such cache.
pub fn update(ed: &mut Editor, cache: &str, log: &dyn Fn(&str)) -> Result<()> {
    if !ed.exists(cache) {
        return Ok(());
    }
    let mut shared = DyldSharedCache::parse(ed.read(cache)?)?;
    let Some(place) = section(&shared) else { return Ok(()) };
    let Value::Dictionary(mut root) = plistedit::parse(&shared.data[place.clone()])? else {
        return Err(crate::unsupported!("launchd's job cache is not a dictionary"));
    };
    let Some(Value::Dictionary(old)) = root.get(JOBS) else {
        return Err(crate::unsupported!("launchd's job cache has no {JOBS}"));
    };

    allow_unlisted_jobs(ed, log)?;
    let mut jobs = Dictionary::new();
    let (mut edited, mut added) = (0, Vec::new());
    for name in ed.list(DAEMONS)?.into_iter().filter(|n| n.ends_with(".plist")) {
        let Some(job) = plistedit::read(ed, &format!("{DAEMONS}/{name}"))? else { continue };
        if job.get("Disabled").and_then(Value::as_boolean) == Some(true) {
            continue;
        }
        let path = format!("/{DAEMONS}/{name}");
        let job = Value::Dictionary(job);
        match old.get(&path) {
            None => added.push(name),
            Some(cached) if *cached != job => edited += 1,
            Some(_) => {}
        }
        jobs.insert(path, job);
    }
    let left_out = old.keys().filter(|k| !jobs.contains_key(k.as_str())).count();
    root.insert(JOBS.into(), Value::Dictionary(jobs));

    // In place: the list only ever shrinks, as Apple's writer doesn't share equal values and this one does.
    let bytes = plistedit::serialize(&Value::Dictionary(root), Format::Binary)?;
    if bytes.len() > place.len() {
        return Err(crate::unsupported!("launchd's job cache: {} bytes don't fit its {}", bytes.len(), place.len()));
    }
    shared.data[place.clone()].copy_from_slice(&padded(bytes, place.len()));
    ed.write(cache, std::mem::take(&mut shared.data), None)?;
    log(&format!("launchd's job cache: {edited} jobs edited, {left_out} left out, added {}", added.join(", ")));
    Ok(())
}

/// A binary property list made `len` bytes long, with zeros between its objects and its offset table, so that the
/// section keeps its size and the image's header isn't touched. The header's page is signed, and the kernel strips a
/// process that reads a page with a wrong hash of its entitlements. Only launchd reads the list itself, but the guest
/// tools' OpenGLES walks every image's header: SpringBoard hung at some boots, waiting for tccd to ask about a right it
/// had, and mediaserverd crashed.
fn padded(mut list: Vec<u8>, len: usize) -> Vec<u8> {
    let field = list.len() - 8; // the trailer's last: where the offset table starts
    let table = u64::from_be_bytes(list[field..].try_into().unwrap()) as usize;
    let slack = len - list.len();
    list[field..].copy_from_slice(&((table + slack) as u64).to_be_bytes());
    list.splice(table..table, std::iter::repeat_n(0, slack));
    list
}

/// Lets launchd run daemons Apple doesn't know. From iOS 9 on it runs only those the jetsam properties mark
/// `ExecuteAllowed`, and their `Global` entry, which stands for every daemon not listed, says no: it_boot, the agent it
/// loads and any daemon added later were refused without a word.
fn allow_unlisted_jobs(ed: &mut Editor, log: &dyn Fn(&str)) -> Result<()> {
    for name in ed.list(DAEMONS)?.into_iter().filter(|n| n.starts_with(LIMITS)) {
        let path = format!("{DAEMONS}/{name}");
        let unlisted = |d: &Dictionary| {
            let daemons = d.get("Version4")?.as_dictionary()?.get("Daemon")?.as_dictionary()?;
            daemons.get("Default")?.as_dictionary()?.get("Global")?.as_dictionary()?.get("ExecuteAllowed")?.as_boolean()
        };
        if plistedit::read(ed, &path)?.as_ref().and_then(unlisted) != Some(false) {
            continue;
        }
        plistedit::rewrite(ed, &path, |d| {
            let daemons = dict(dict(d, "Version4"), "Daemon");
            dict(dict(daemons, "Default"), "Global").insert("ExecuteAllowed".into(), true.into());
            Ok(())
        })?;
        log(&format!("{name}: daemons it doesn't list may run"));
    }
    Ok(())
}

/// Where the job cache's section is in the shared cache file.
fn section(shared: &DyldSharedCache) -> Option<Range<usize>> {
    let b = &shared.data;
    for (cmd, at) in shared.load_commands(shared.image(IMAGE)?) {
        if cmd != LC_SEGMENT {
            continue;
        }
        for header in (0..le32(b, at + 48) as usize).map(|i| at + 56 + 68 * i) {
            if c_bytes(b, header) == SECTION {
                let start = shared.file_offset(le32(b, header + 32) as u64)?;
                let end = start + le32(b, header + 36) as usize;
                return (end <= b.len()).then_some(start..end);
            }
        }
    }
    None
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn pads_a_list_without_changing_it() {
        let list = Value::Array((0..40).map(|i| Value::String(format!("job {i}"))).collect());
        let bytes = plistedit::serialize(&list, Format::Binary).unwrap();
        for slack in [0, 1, 5000] {
            let longer = padded(bytes.clone(), bytes.len() + slack);
            assert_eq!(longer.len(), bytes.len() + slack);
            assert_eq!(plistedit::parse(&longer).unwrap(), list);
        }
    }
}
