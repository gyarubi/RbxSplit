# RbxSplit

Roblox 게임 서버 트래픽만 VPN을 거치지 않게 하는 Windows용 분할 터널링 도구입니다.
WireGuard 프로필(`.conf`)을 WireSock Secure Connect용으로 변환하고, 접속한 서버의 위치와 예상 지연을 보여줍니다.

Roblox와 무관한 비공식 도구입니다. 게임 클라이언트를 수정하거나 게임 프로세스에 접근하지 않습니다.

## 사용법

1. Releases에서 `RbxSplit.zip`을 받아 쓰기가 되는 폴더에 풉니다.
2. `RbxSplit.exe`를 실행하고 `Settings`에서 원본 `.conf`를 고릅니다.
3. 구역 확인이 끝나면 `Convert`를 누릅니다. 원본 옆에 `-split.conf`가 생기고, 원본은 바뀌지 않습니다.
4. 새 파일을 WireSock Secure Connect에 불러와 연결한 뒤 Roblox에 접속합니다.

`.conf` 파일에는 VPN 개인 키가 들어 있습니다. 다른 사람에게 주거나 이 저장소에 올리지 마세요.

## 동작 방식

- 실행할 때마다 [RIPEstat](https://stat.ripe.net)에서 Roblox 네트워크(AS22697)의 주소 대역을 조회합니다.
- 각 구역의 웹 서버가 유효한 Roblox 인증서를 내놓는지 확인하고, 통과한 구역만 `DisallowedIPs`에 넣습니다.
- 웹 서버가 있는 앞쪽 주소(`.0`-`.31`)는 VPN에 남깁니다.
- Roblox 로그에서 접속한 게임 서버를 읽습니다. 제외한 범위로 웹 연결이 나가면 그 범위를 다시 VPN으로 돌립니다.
- 지연은 같은 구역의 웹 서버까지 잰 예상치라 게임 안의 핑보다 낮게 나옵니다.

프로그램이 만드는 기록(`profile-path.txt`, `game-servers.txt` 등)은 exe와 같은 폴더에만 저장됩니다.

## 빌드

[w64devkit](https://github.com/skeeto/w64devkit) 2.12.1을 `toolchain\w64devkit`에 풀고 실행합니다.

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File build.ps1
```

시험을 통과하면 `dist\RbxSplit.exe`가 만들어집니다.

## 사용한 라이브러리

[Dear ImGui](https://github.com/ocornut/imgui) v1.93.1 (MIT, `third_party/imgui/LICENSE.txt`)

## 라이선스

[MIT](LICENSE)
