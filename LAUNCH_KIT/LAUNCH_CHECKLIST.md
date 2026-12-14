# Earshot v1.0 - Simple $0 Launch Checklist (GitHub + Ko-fi)

## Step 1: Create Your GitHub Repo
1. Go to https://github.com/new and create a public repository named `earshot` (leave README/.gitignore/license unchecked).
2. Extract `Earshot-v1.0-GitHub-Launch-Kit.zip` to a folder on your PC (for example, `C:\Dev\earshot`).
3. Open PowerShell inside the `earshot` folder and push:
   ```powershell
   git init -b main
   git add .
   git commit -m "Earshot v1.0"
   git remote add origin https://github.com/meanialninja-dot/earshot.git
   git push -u origin main
   ```

## Step 2: Trigger Your Free Public MSVC Release Build
1. In the same PowerShell window, tag and push `v1.0.0`:
   ```powershell
   git tag v1.0.0
   git push origin v1.0.0
   ```
2. Open the **Actions** tab on `https://github.com/meanialninja-dot/earshot`. In about 1 minute, GitHub's free Windows runner compiles `Earshot.exe` with Microsoft's MSVC compiler, generates `SHA256SUMS.txt`, and publishes `Earshot-v1.0.0-win64.zip` to your **Releases** page.

## Step 3: VirusTotal + Microsoft Defender Clean Submission
1. Download `Earshot-v1.0.0-win64.zip` from your GitHub Release and extract `Earshot.exe`.
2. Scan `Earshot.exe` at https://www.virustotal.com/ and copy the results link (paste it into your GitHub Release notes and `LAUNCH_KIT/launch_posts.md`).
3. Submit `Earshot.exe` at https://www.microsoft.com/en-us/wdsi/filesubmission as a **Software developer** so Microsoft Defender whitelists the file hash.

## Step 4: Link Ko-fi & Share
1. Make sure your Ko-fi page (`https://ko-fi.com/meanialninjadot`) has PayPal or Stripe connected and a short bio mentioning Earshot.
2. Record a quick 15-second screen capture showing Compact Mixer Mode + a global hotkey OSD pop-up.
3. Share the post from `LAUNCH_KIT/launch_posts.md` on `r/Windows11`, `r/pcgaming`, `r/coolgithubprojects`, and gaming Discords.
