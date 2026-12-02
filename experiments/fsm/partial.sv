module partial(input logic clk, rst_n, en, input logic [1:0] op);
    typedef enum logic { WAITING, ACTIVE } state_t;
    state_t state;
    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) state <= WAITING;
        else case (state)
            WAITING: if (en) begin
                casez (op)
                    2'b1?: state <= ACTIVE;
                    default: state <= WAITING;
                endcase
            end
            ACTIVE: state <= WAITING;
        endcase
    end
endmodule

