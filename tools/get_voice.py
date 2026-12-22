from pathlib import Path
import subprocess,zipfile,tempfile,hashlib
versions={"esp-sr":"2.2.0","esp_audio_codec":"2.5.0","esp_codec_dev":"1.5.4","esp-dsp":"1.6.0","dl_fft":"0.2.0"}
import concurrent.futures
def get(k):
 v=versions[k]; n=f'espressif__{k}'
 target=Path('components')/n
 if (target/'CMakeLists.txt').exists():return
 file=Path('../xz')/(k+'.zip')
 if not file.exists():
  file=Path('.cache/components')/(k+'.zip')
 file.parent.mkdir(parents=True,exist_ok=True)
 if not file.exists():subprocess.run(['curl','-fLsS','--retry-all-errors','--retry','5','--retry-delay','2','--max-time','180',f'https://components-file.espressif.cn/components/espressif/{k}/{v}/{n}-v{v}.zip','-o',str(file)],check=True)
 print(k,hashlib.sha256(file.read_bytes()).hexdigest(),flush=True)
 with zipfile.ZipFile(file) as z:z.extractall(target)
with concurrent.futures.ThreadPoolExecutor(3) as pool:list(pool.map(get,versions))
for path,old,new in [('dl_fft/CMakeLists.txt','set(requires       esp-dsp)','set(requires       espressif__esp-dsp)'),('esp_codec_dev/platform/audio_codec_ctrl_i2c.c','ESP_IDF_VERSION_VAL(5, 3, 0)','ESP_IDF_VERSION_VAL(5, 2, 0)')]:
 p=Path('components/espressif__'+path)
 p.write_text(p.read_text().replace(old,new))
