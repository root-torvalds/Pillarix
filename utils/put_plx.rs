use std::env;
use std::fs::{self, File, OpenOptions};
use std::io::{Read, Seek, SeekFrom, Write};
use std::process;

const BLOCK_SIZE: usize = 1024;
const EXT4_MAGIC: u16 = 0xEF53;
const EXT4_EXTENT_MAGIC: u16 = 0xF30A;

fn rd_u16(buf: &[u8], off: usize) -> u16 {
    u16::from_le_bytes([buf[off], buf[off + 1]])
}
fn rd_u32(buf: &[u8], off: usize) -> u32 {
    u32::from_le_bytes([buf[off], buf[off + 1], buf[off + 2], buf[off + 3]])
}
fn wr_u16(buf: &mut [u8], off: usize, v: u16) {
    buf[off..off + 2].copy_from_slice(&v.to_le_bytes());
}
fn wr_u32(buf: &mut [u8], off: usize, v: u32) {
    buf[off..off + 4].copy_from_slice(&v.to_le_bytes());
}

#[derive(Copy, Clone)]
struct GroupDesc {
    bbm_blk: u32,
    ibm_blk: u32,
    itable_blk: u32,
}

struct Ext4Img {
    file: File,
    inodes_count: u32,
    blocks_count: u32,
    blocks_per_group: u32,
    inodes_per_group: u32,
    first_ino: u32,
    first_data_block: u32,
    groups: Vec<GroupDesc>,
}

impl Ext4Img {
    fn open(path: &str) -> Result<Self, String> {
        let mut file = OpenOptions::new()
            .read(true)
            .write(true)
            .open(path)
            .map_err(|e| format!("Failed to open '{}': {}", path, e))?;

        let sb = Self::rd_blk_raw(&mut file, 1)?;
        if rd_u16(&sb, 0x38) != EXT4_MAGIC {
            return Err("Invalid ext4 superblock magic (run 'install' in Pillarix first)".into());
        }
        let inodes_count = rd_u32(&sb, 0x00).max(256);
        let blocks_count = rd_u32(&sb, 0x04).max(8192);
        let first_data_block = rd_u32(&sb, 0x14).max(1);
        let blocks_per_group = rd_u32(&sb, 0x20).max(8192);
        let inodes_per_group = rd_u32(&sb, 0x28).max(256);
        let first_ino = rd_u32(&sb, 0x54).max(11);

        let num_groups = ((blocks_count - first_data_block + blocks_per_group - 1) / blocks_per_group).max(1);
        let mut groups = Vec::new();
        let bgd = Self::rd_blk_raw(&mut file, 2)?;
        for g in 0..num_groups.min(32) as usize {
            let off = g * 32;
            let bbm_blk = rd_u32(&bgd, off);
            let ibm_blk = rd_u32(&bgd, off + 4);
            let itable_blk = rd_u32(&bgd, off + 8);
            if bbm_blk == 0 || ibm_blk == 0 || itable_blk == 0 {
                break;
            }
            groups.push(GroupDesc { bbm_blk, ibm_blk, itable_blk });
        }
        if groups.is_empty() {
            return Err("No valid ext4 block groups found".into());
        }

        Ok(Self {
            file,
            inodes_count,
            blocks_count,
            blocks_per_group,
            inodes_per_group,
            first_ino,
            first_data_block,
            groups,
        })
    }

    fn rd_blk_raw(file: &mut File, blk: u32) -> Result<[u8; BLOCK_SIZE], String> {
        let mut buf = [0u8; BLOCK_SIZE];
        file.seek(SeekFrom::Start(blk as u64 * BLOCK_SIZE as u64))
            .map_err(|e| format!("seek blk {}: {}", blk, e))?;
        file.read_exact(&mut buf)
            .map_err(|e| format!("read blk {}: {}", blk, e))?;
        Ok(buf)
    }

    fn rd(&mut self, blk: u32) -> Result<[u8; BLOCK_SIZE], String> {
        Self::rd_blk_raw(&mut self.file, blk)
    }

    fn wr(&mut self, blk: u32, buf: &[u8; BLOCK_SIZE]) -> Result<(), String> {
        self.file
            .seek(SeekFrom::Start(blk as u64 * BLOCK_SIZE as u64))
            .map_err(|e| format!("seek blk {}: {}", blk, e))?;
        self.file
            .write_all(buf)
            .map_err(|e| format!("write blk {}: {}", blk, e))?;
        Ok(())
    }

    fn inode_loc(&self, ino: u32) -> (u32, usize) {
        let idx = ino - 1;
        let g = ((idx / self.inodes_per_group) as usize).min(self.groups.len() - 1);
        let local = idx % self.inodes_per_group;
        (self.groups[g].itable_blk + local / 4, ((local % 4) * 256) as usize)
    }

    fn read_inode(&mut self, ino: u32) -> Result<[u8; 256], String> {
        let (blk, off) = self.inode_loc(ino);
        let b = self.rd(blk)?;
        let mut out = [0u8; 256];
        out.copy_from_slice(&b[off..off + 256]);
        Ok(out)
    }

    fn write_inode(&mut self, ino: u32, raw: &[u8; 256]) -> Result<(), String> {
        let (blk, off) = self.inode_loc(ino);
        let mut b = self.rd(blk)?;
        b[off..off + 256].copy_from_slice(raw);
        self.wr(blk, &b)
    }

    fn get_inode_extents(&self, inode: &[u8; 256]) -> Result<Vec<(u32, u32)>, String> {
        let magic = rd_u16(inode, 40);
        if magic != EXT4_EXTENT_MAGIC {
            return Err("Inode does not use ext4 extents".into());
        }
        let entries = rd_u16(inode, 42) as usize;
        let depth = rd_u16(inode, 46);
        if depth != 0 {
            return Err("Extent depth > 0 not supported".into());
        }
        let mut res = Vec::new();
        for i in 0..entries.min(4) {
            let eoff = 52 + i * 12;
            let len = rd_u16(inode, eoff + 4) as u32;
            let start_lo = rd_u32(inode, eoff + 8);
            if len > 0 && start_lo > 0 {
                res.push((start_lo, len));
            }
        }
        Ok(res)
    }

    fn free_inode_blocks(&mut self, ino: u32) -> Result<(), String> {
        let inode = self.read_inode(ino)?;
        if let Ok(exts) = self.get_inode_extents(&inode) {
            for (start, len) in exts {
                for b in start..start + len {
                    if b < self.first_data_block {
                        continue;
                    }
                    let rel = b - self.first_data_block;
                    let g = (rel / self.blocks_per_group) as usize;
                    let idx = (rel % self.blocks_per_group) as usize;
                    if g < self.groups.len() && idx / 8 < BLOCK_SIZE {
                        let bbm_blk = self.groups[g].bbm_blk;
                        let mut bbm = self.rd(bbm_blk)?;
                        bbm[idx / 8] &= !(1u8 << (idx % 8));
                        self.wr(bbm_blk, &bbm)?;
                    }
                }
            }
        }
        Ok(())
    }

    fn gc_orphans(&mut self) -> Result<(u32, u32), String> {
        let max_ino = self.inodes_count.min(self.inodes_per_group) as usize;
        let max_blk = self.blocks_count.min(self.blocks_per_group) as usize;
        let mut used_ino = vec![false; max_ino + 1];
        let mut used_blk = vec![false; max_blk];

        for i in 1..=(self.first_ino as usize).min(max_ino) {
            used_ino[i] = true;
        }
        for b in 0..1150usize.min(max_blk) {
            used_blk[b] = true;
        }

        let mut stack = vec![2u32];
        used_ino[2] = true;

        while let Some(ino) = stack.pop() {
            let inode = match self.read_inode(ino) {
                Ok(v) => v,
                Err(_) => continue,
            };
            let mode = rd_u16(&inode, 0);
            let exts = match self.get_inode_extents(&inode) {
                Ok(e) => e,
                Err(_) => continue,
            };
            for &(start, len) in &exts {
                for b in start..start + len {
                    if (b as usize) < max_blk {
                        used_blk[b as usize] = true;
                    }
                }
            }
            if (mode & 0xF000) == 0x4000 {
                for &(start, len) in &exts {
                    for b in start..start + len {
                        let dbuf = self.rd(b)?;
                        let mut pos = 0usize;
                        while pos + 8 <= BLOCK_SIZE {
                            let e_ino = rd_u32(&dbuf, pos);
                            let rec_len = rd_u16(&dbuf, pos + 4) as usize;
                            let nlen = dbuf[pos + 6] as usize;
                            if e_ino != 0 && (e_ino as usize) <= max_ino && pos + 8 + nlen <= BLOCK_SIZE {
                                if !used_ino[e_ino as usize] {
                                    used_ino[e_ino as usize] = true;
                                    stack.push(e_ino);
                                }
                            }
                            if rec_len < 8 || pos + rec_len >= BLOCK_SIZE {
                                break;
                            }
                            pos += rec_len;
                        }
                    }
                }
            }
        }

        let mut ibm = self.rd(self.groups[0].ibm_blk)?;
        let mut freed_ino = 0u32;
        for i in (self.first_ino as usize)..=(max_ino.min(BLOCK_SIZE * 8)) {
            let byte = (i - 1) / 8;
            let bit = (i - 1) % 8;
            let was = (ibm[byte] & (1 << bit)) != 0;
            if was && !used_ino[i] {
                ibm[byte] &= !(1 << bit);
                freed_ino += 1;
            }
        }
        self.wr(self.groups[0].ibm_blk, &ibm)?;

        let mut bbm = self.rd(self.groups[0].bbm_blk)?;
        let mut freed_blk = 0u32;
        for b in 1150usize..max_blk.min(BLOCK_SIZE * 8) {
            let idx = b - self.first_data_block as usize;
            let byte = idx / 8;
            let bit = idx % 8;
            if byte < BLOCK_SIZE {
                let was = (bbm[byte] & (1 << bit)) != 0;
                if was && !used_blk[b] {
                    bbm[byte] &= !(1 << bit);
                    freed_blk += 1;
                }
            }
        }
        self.wr(self.groups[0].bbm_blk, &bbm)?;
        Ok((freed_ino, freed_blk))
    }

    fn alloc_inode(&mut self) -> Result<u32, String> {
        for attempt in 0..2 {
            let mut ibm = self.rd(self.groups[0].ibm_blk)?;
            let limit = self.inodes_count.min((BLOCK_SIZE * 8) as u32);
            for i in self.first_ino..=limit {
                let byte = ((i - 1) / 8) as usize;
                let bit = (i - 1) % 8;
                if (ibm[byte] & (1 << bit)) == 0 {
                    ibm[byte] |= 1 << bit;
                    self.wr(self.groups[0].ibm_blk, &ibm)?;
                    return Ok(i);
                }
            }
            if attempt == 0 {
                let (fi, fb) = self.gc_orphans()?;
                eprintln!("[put_plx] GC reclaimed {} leaked inodes, {} blocks", fi, fb);
            }
        }
        Err("No free inodes available on disk image".into())
    }

    fn alloc_blocks(&mut self, count: u32) -> Result<u32, String> {
        let exts = self.alloc_extents(count, 1)?;
        Ok(exts[0].0)
    }

    /* Выделяет до max_extents непрерывных фрагментов по всем группам блоков */
    fn alloc_extents(&mut self, total_count: u32, max_extents: usize) -> Result<Vec<(u32, u32)>, String> {
        for attempt in 0..2 {
            let mut remaining = total_count;
            let mut result: Vec<(u32, u32)> = Vec::new();
            let mut touched_bbms: Vec<(usize, [u8; BLOCK_SIZE])> = Vec::new();

            for g in 0..self.groups.len() {
                if remaining == 0 || result.len() >= max_extents {
                    break;
                }
                let g_start = self.first_data_block + (g as u32) * self.blocks_per_group;
                let g_end = (g_start + self.blocks_per_group).min(self.blocks_count);
                let first_cand = if g == 0 { 1150.max(g_start) } else { g_start };
                let mut bbm = self.rd(self.groups[g].bbm_blk)?;

                // Если можно взять одним куском — берём; иначе берём максимально длинные куски
                let mut b = first_cand;
                while b < g_end && remaining > 0 && result.len() < max_extents {
                    let idx = (b - g_start) as usize;
                    if idx / 8 >= BLOCK_SIZE {
                        break;
                    }
                    if (bbm[idx / 8] & (1 << (idx % 8))) != 0 {
                        b += 1;
                        continue;
                    }
                    let run_start = b;
                    let mut run_len = 0u32;
                    while b < g_end && run_len < remaining {
                        let ridx = (b - g_start) as usize;
                        if ridx / 8 >= BLOCK_SIZE || (bbm[ridx / 8] & (1 << (ridx % 8))) != 0 {
                            break;
                        }
                        run_len += 1;
                        b += 1;
                    }
                    // Если это последний возможный экстент, он должен покрыть весь remaining
                    if run_len == remaining || (result.len() + 1 < max_extents && run_len >= 64) {
                        for k in run_start..run_start + run_len {
                            let ki = (k - g_start) as usize;
                            bbm[ki / 8] |= 1 << (ki % 8);
                        }
                        result.push((run_start, run_len));
                        remaining -= run_len;
                    }
                }
                touched_bbms.push((g, bbm));
            }

            if remaining == 0 {
                for (g, bbm) in touched_bbms {
                    self.wr(self.groups[g].bbm_blk, &bbm)?;
                }
                return Ok(result);
            }
            if attempt == 0 {
                let (fi, fb) = self.gc_orphans()?;
                eprintln!("[put_plx] GC reclaimed {} leaked inodes, {} blocks", fi, fb);
            }
        }
        Err(format!("No {} free blocks found (expand disk.img with resize2fs)", total_count))
    }

    fn get_dir_block(&mut self, ino: u32) -> Result<u32, String> {
        let inode = self.read_inode(ino)?;
        let mode = rd_u16(&inode, 0);
        if (mode & 0xF000) != 0x4000 {
            return Err(format!("Inode {} is not a directory", ino));
        }
        let exts = self.get_inode_extents(&inode)?;
        exts.first()
            .map(|e| e.0)
            .ok_or_else(|| format!("Directory inode {} has no data block", ino))
    }

    fn find_entry(&mut self, dir_blk: u32, name: &[u8]) -> Result<Option<(usize, u32)>, String> {
        let dbuf = self.rd(dir_blk)?;
        let mut pos = 0usize;
        while pos + 8 <= BLOCK_SIZE {
            let e_ino = rd_u32(&dbuf, pos);
            let rec_len = rd_u16(&dbuf, pos + 4) as usize;
            let nlen = dbuf[pos + 6] as usize;
            if e_ino != 0 && pos + 8 + nlen <= BLOCK_SIZE && &dbuf[pos + 8..pos + 8 + nlen] == name {
                return Ok(Some((pos, e_ino)));
            }
            if rec_len < 8 || pos + rec_len >= BLOCK_SIZE {
                break;
            }
            pos += rec_len;
        }
        Ok(None)
    }

    fn add_dir_entry(&mut self, dir_blk: u32, entry_ino: u32, name: &[u8], ftype: u8) -> Result<(), String> {
        let mut dbuf = self.rd(dir_blk)?;
        let need = (8 + name.len() + 3) & !3;
        let mut pos = 0usize;
        while pos + 8 <= BLOCK_SIZE {
            let e_ino = rd_u32(&dbuf, pos);
            let rec_len = rd_u16(&dbuf, pos + 4) as usize;
            let nlen = dbuf[pos + 6] as usize;
            if rec_len == 0 {
                if pos + need > BLOCK_SIZE {
                    return Err("Target directory block full".into());
                }
                wr_u32(&mut dbuf, pos, entry_ino);
                wr_u16(&mut dbuf, pos + 4, (BLOCK_SIZE - pos) as u16);
                dbuf[pos + 6] = name.len() as u8;
                dbuf[pos + 7] = ftype;
                dbuf[pos + 8..pos + 8 + name.len()].copy_from_slice(name);
                return self.wr(dir_blk, &dbuf);
            }
            if pos + rec_len >= BLOCK_SIZE {
                let actual = if e_ino != 0 { (8 + nlen + 3) & !3 } else { 0 };
                if pos + actual + need > BLOCK_SIZE {
                    return Err("Target directory block full".into());
                }
                if e_ino != 0 {
                    wr_u16(&mut dbuf, pos + 4, actual as u16);
                    pos += actual;
                }
                let rem = (BLOCK_SIZE - pos) as u16;
                wr_u32(&mut dbuf, pos, entry_ino);
                wr_u16(&mut dbuf, pos + 4, rem);
                dbuf[pos + 6] = name.len() as u8;
                dbuf[pos + 7] = ftype;
                dbuf[pos + 8..pos + 8 + name.len()].copy_from_slice(name);
                return self.wr(dir_blk, &dbuf);
            }
            pos += rec_len;
        }
        Err("Target directory block full".into())
    }

    fn create_subdir(&mut self, parent_ino: u32, parent_blk: u32, name: &[u8]) -> Result<u32, String> {
        let new_ino = self.alloc_inode()?;
        let new_blk = self.alloc_blocks(1)?;

        let mut dbuf = [0u8; BLOCK_SIZE];
        wr_u32(&mut dbuf, 0, new_ino);
        wr_u16(&mut dbuf, 4, 12);
        dbuf[6] = 1;
        dbuf[7] = 2;
        dbuf[8] = b'.';

        wr_u32(&mut dbuf, 12, parent_ino);
        wr_u16(&mut dbuf, 16, 1012);
        dbuf[18] = 2;
        dbuf[19] = 2;
        dbuf[20..22].copy_from_slice(b"..");
        self.wr(new_blk, &dbuf)?;

        let mut it = [0u8; 256];
        wr_u16(&mut it, 0, 0x41ED);
        wr_u32(&mut it, 4, 1024);
        wr_u16(&mut it, 26, 2);
        wr_u32(&mut it, 28, 2);
        wr_u32(&mut it, 32, 0x0008_0000);
        wr_u16(&mut it, 40, EXT4_EXTENT_MAGIC);
        wr_u16(&mut it, 42, 1);
        wr_u16(&mut it, 44, 4);
        wr_u16(&mut it, 56, 1);
        wr_u32(&mut it, 60, new_blk);
        self.write_inode(new_ino, &it)?;

        self.add_dir_entry(parent_blk, new_ino, name, 2)?;
        Ok(new_ino)
    }

    fn write_file(&mut self, dest_path: &str, data: &[u8]) -> Result<(u32, u32, u32), String> {
        let clean = dest_path.trim_matches('/');
        if clean.is_empty() {
            return Err("Destination path cannot be empty".into());
        }
        let parts: Vec<&str> = clean.split('/').filter(|s| !s.is_empty()).collect();
        let (dir_parts, file_name) = (&parts[..parts.len() - 1], parts[parts.len() - 1]);

        let mut curr_ino = 2u32;
        for d in dir_parts {
            let dir_blk = self.get_dir_block(curr_ino)?;
            curr_ino = match self.find_entry(dir_blk, d.as_bytes())? {
                Some((_, ino)) => ino,
                None => self.create_subdir(curr_ino, dir_blk, d.as_bytes())?,
            };
        }

        let target_dir_blk = self.get_dir_block(curr_ino)?;
        let existing = self.find_entry(target_dir_blk, file_name.as_bytes())?;

        let ino = if let Some((_, old_ino)) = existing {
            self.free_inode_blocks(old_ino)?;
            old_ino
        } else {
            self.alloc_inode()?
        };

        let num_blocks = ((data.len() + BLOCK_SIZE - 1) / BLOCK_SIZE).max(1) as u32;
        let exts = self.alloc_extents(num_blocks, 4)?;

        let mut file_blk_idx = 0u32;
        for &(start_blk, len) in &exts {
            for k in 0..len {
                let mut fbuf = [0u8; BLOCK_SIZE];
                let s = file_blk_idx as usize * BLOCK_SIZE;
                if s < data.len() {
                    let take = (data.len() - s).min(BLOCK_SIZE);
                    fbuf[..take].copy_from_slice(&data[s..s + take]);
                }
                self.wr(start_blk + k, &fbuf)?;
                file_blk_idx += 1;
            }
        }

        let mut it = [0u8; 256];
        wr_u16(&mut it, 0, 0x81ED);
        wr_u32(&mut it, 4, data.len() as u32);
        wr_u16(&mut it, 26, 1);
        wr_u32(&mut it, 28, num_blocks * 2);
        wr_u32(&mut it, 32, 0x0008_0000);
        wr_u16(&mut it, 40, EXT4_EXTENT_MAGIC);
        wr_u16(&mut it, 42, exts.len() as u16);
        wr_u16(&mut it, 44, 4);

        let mut logical_blk = 0u32;
        for (i, &(start_blk, len)) in exts.iter().enumerate() {
            let eoff = 52 + i * 12;
            wr_u32(&mut it, eoff, logical_blk);
            wr_u16(&mut it, eoff + 4, len as u16);
            wr_u16(&mut it, eoff + 6, 0);
            wr_u32(&mut it, eoff + 8, start_blk);
            logical_blk += len;
        }
        self.write_inode(ino, &it)?;

        if existing.is_none() {
            self.add_dir_entry(target_dir_blk, ino, file_name.as_bytes(), 1)?;
        }

        Ok((ino, exts[0].0, num_blocks))
    }
}

fn main() {
    let args: Vec<String> = env::args().collect();
    if args.len() != 4 {
        eprintln!("Usage: put_plx <disk.img> <src_file> <dest_path>");
        process::exit(1);
    }

    let img_path = &args[1];
    let src_path = &args[2];
    let dest_path = &args[3];

    let data = match fs::read(src_path) {
        Ok(d) => d,
        Err(e) => {
            eprintln!("Error reading '{}': {}", src_path, e);
            process::exit(1);
        }
    };
    if data.is_empty() || data.len() > 32 * 1024 * 1024 {
        eprintln!("Error: file size must be 1..33554432 bytes (got {})", data.len());
        process::exit(1);
    }

    let mut img = match Ext4Img::open(img_path) {
        Ok(i) => i,
        Err(e) => {
            eprintln!("Error opening image: {}", e);
            process::exit(1);
        }
    };

    match img.write_file(dest_path, &data) {
        Ok((ino, blk, nblks)) => {
            println!(
                "Written /{} ({} bytes) -> inode {}, start_blk {}, {} blocks",
                dest_path.trim_matches('/'),
                data.len(),
                ino,
                blk,
                nblks
            );
        }
        Err(e) => {
            eprintln!("Error writing /{}: {}", dest_path.trim_matches('/'), e);
            process::exit(1);
        }
    }
}
