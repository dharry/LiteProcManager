# LiteProcManager

![Platform](https://img.shields.io/badge/Platform-Windows%2010%2F11%20(x64)-blue.svg) ![Language](https://img.shields.io/badge/Language-C%2B%2B17-00599C.svg)![Architecture](https://img.shields.io/badge/UI-Win32%20Native%20%2F%20Common%20Controls-green.svg)



![logo](./img/logo.webp)

## 概要

LiteProcManagerはWindowsのタスクマネージャーよりそこそこ超軽量なプロセスマネージャー＆Windowsサービス管理ツールです。
最小限のCPU負荷と省メモリで軽快に動作します。
またこのアプリケーションは9割ほどAIで実装しています。



## 主な機能

### 1. プロセス管理
* プロセス一覧表示
  * Windowsタスクマネージャと同じ項目を表示
  * 親プロセスと子プロセスの親子関係を階層構造（ツリービュー）で視覚的に把握可能
* ウィンドウからプロセスを特定
  * ツールバーの照準（⊕）を対象ウィンドウまでドラッグして離すと、一覧またはツリーで所有プロセスを選択。Escでキャンセルできます。
* プロセス操作
  * プロセスの強制終了
  * プロセスの実行優先度の動的変更
* フィルター＆検索
  * クイック検索バーによるインクリメンタル絞り込み
  * カラム条件指定による高度な条件フィルター
  * プロセスタブの［保存済み ▾］から、検索語・列条件・並べ替えを名前付きで保存し、次回起動後も呼び出せます。名前の変更・削除は同メニューの［保存済みフィルターの管理…］で行えます。
* 柔軟なカラムカスタマイズ
  * 表示したい項目の選択ダイアログ、列幅や並び替えの自動保存。
* クリップボード連携
  * 選択プロセスの情報をセル単位、JSON形式、TSV形式でコピー

![Main](./img/main.webp)



### 2. Windows サービス管理
* サービス一覧
  * システムに登録されている全Windowsサービス情報を一覧表示
* サービスの操作
  * サービスの開始、停止、再起動
  * スタートアップの種類変更

![Service](./img/service.webp)



### 3. プロセス監視＆アラート通知

* リアルタイムプロセス監視
  * 指定したプロセス名に対する終了イベントの検知
  * 指定したプロセス名に対するリソース判定
* トースト通知
  * 監視対象プロセスのイベント発生時にデスクトップ右下にモダンなトースト通知を表示

![Toast_warn](./img/toast_warn.webp)



### 4. UI・ユーザビリティ
* 更新インターバル設定
  * 更新頻度を自由に変更可能
  
* 常に最前面に表示 (Always on Top)
  * ワンクリックでウィンドウの最前面表示を切り替え
  
* タスクトレイ常駐
  * 最小化時やクローズ時にタスクトレイへ格納しバックグラウンドでの常駐動作に対応
  
* 管理者権限での再起動
  * 特権が必要なプロセス操作のためにUAC昇格によるワンクリック再起動ボタンを配置
  
  

## ビルド方法

### 1. 前提要件
* OS: Windows 10 / 11 (x64)
* 開発環境: Visual Studio 2026（ v145 ツールセット対応）
* ソリューション [LiteProcManager.slnx](LiteProcManager.slnx)
* インストーラー: Inno Setup 7

### 2.  ビルド
リリース時は、ルートの `VERSION` に `メジャー.マイナー.パッチ` の形式で新しい番号を記入してからビルドします。Visual Studio と CMake は、アプリのバージョン表示、EXE のバージョン情報、マニフェストをこの値から生成します。インストーラーも同じファイルを参照します。


```cmd
> build.bat
```

### 3. AddressSanitizer でテストする

Visual Studio 2026 の「C++ AddressSanitizer」コンポーネントをインストールし、リポジトリのルートで実行します。

```cmd
.\test-asan.bat
```

バッチはアプリとテスト DLL を `ASan | x64` でビルドし、x64 の VSTest で単体テストを実行します。結果は `bin\ASan\TestResults\` の TRX に、ASan がエラーを検出した場合のダンプは `bin\ASan\unit-asan.dmp` に保存されます。

GUI を確認するには、起動中の LiteProcManager を終了し、Visual Studio 2026 の x64 Native Tools Command Prompt で次を実行します。

```cmd
set "ASAN_SAVE_DUMPS=%CD%\bin\ASan\gui-asan.dmp"
bin\ASan\LiteProcManager.exe
```

自動更新中にプロセス・パフォーマンス・サービスのタブを切り替え、設定画面を開閉し、手動更新の直後に終了します。エラーが出た場合は、ダンプと同じビルドの PDB を使って解析できます。


## ライセンス

本ソフトウェアのソースコードは Apache License 2.0 のもとで公開されています。詳細については LICENSE ファイルまたは各ソースファイルをご確認ください。
