# Hooah Lambda H100 Kit

1. Launch a `1x NVIDIA H100 PCIe` (80 GB, Ubuntu) instance in Lambda Cloud with your SSH key.
2. Paste the instance IP (one line) into `lambda-ip.txt` at the `hooah` root folder. For a provider other than Lambda, write `user@host:port` instead (for example `root@203.0.113.7:40022`); a plain IP means `ubuntu` on port 22.
3. Upload compiler, scripts, and `hooah_train_4.jsonl` + install remote environment:
   ```powershell
   powershell -NoProfile -ExecutionPolicy Bypass -File training\lambda\setup.ps1
   ```
4. Write one job line into `training\lambda\next-job.txt`, e.g.:
   - `train 9b-bf16 9b hooah_train_4.jsonl --seed 3407`
   - `train 27b-s1 27b hooah_train_4.jsonl --seed 3407`
5. Launch, monitor, and fetch:
   - `training\lambda\start.ps1`
   - `training\lambda\status.ps1`
   - `training\lambda\fetch.ps1`
6. **Terminate the instance in the Lambda Cloud dashboard** once fetch completes.
