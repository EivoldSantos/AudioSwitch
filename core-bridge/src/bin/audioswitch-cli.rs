use std::process::ExitCode;

fn main() -> ExitCode {
    let args: Vec<_> = std::env::args_os().skip(1).collect();
    if args.len() != 2 || args[0] != "probe" {
        eprintln!("Usage: audioswitch-cli probe <media-file>");
        return ExitCode::from(2);
    }
    let Some(path) = args[1].to_str() else {
        eprintln!("The media path is not valid UTF-8.");
        return ExitCode::from(2);
    };
    match audioswitch_core::probe(path) {
        Ok(result) => {
            println!("{result}");
            if result["ok"] == true { ExitCode::SUCCESS } else { ExitCode::FAILURE }
        }
        Err(error) => {
            eprintln!("{error}");
            ExitCode::FAILURE
        }
    }
}
